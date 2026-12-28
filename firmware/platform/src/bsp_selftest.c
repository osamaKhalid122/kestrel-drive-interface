#include "bsp_selftest.h"
#include "bsp_config.h"
#include "bsp_clock.h"
#include "bsp_iwdg.h"
#include <stddef.h>

#if defined(BUILD_PROFILE_RELEASE) && (defined(KDI1_TEST_HOOKS) || defined(KDI1_PLATFORM_TEST_HOOKS))
#error "WP1-P2-06: Test hooks forbidden in BUILD_PROFILE_RELEASE"
#endif

typedef struct {
    const uint8_t *flash_base;
    size_t         flash_len;
    size_t         flash_pos;
    uint32_t       flash_crc_acc;
    uint32_t       expected_crc;
    uint32_t      *ram_words;
    size_t         ram_count;
    size_t         ram_pos;
    bool           initialized;
} bsp_rt_selftest_ctx_t;

static bsp_st_status_t       s_startup_st = BSP_ST_PENDING;
static bsp_st_status_t       s_runtime_st = BSP_ST_PENDING;
static bsp_rt_selftest_ctx_t s_rt_ctx     = { NULL, 0u, 0u, BSP_SELFTEST_CRC32_INIT, 0u, NULL, 0u, 0u, false };
#if defined(KDI1_PLATFORM_TEST_HOOKS)
static bool   s_inject_cpu_fail     = false;
static bool   s_inject_ram_fail     = false;
static size_t s_inject_ram_fail_idx = 0u;
void bsp_selftest_test_inject_faults(bool cpu_fail, bool ram_fail);
void bsp_selftest_test_inject_faults(bool cpu_fail, bool ram_fail)
{
    s_inject_cpu_fail     = cpu_fail;
    s_inject_ram_fail     = ram_fail;
    s_inject_ram_fail_idx = 0u;
}
void bsp_selftest_test_inject_ram_fail_at(bool enable, size_t idx);
void bsp_selftest_test_inject_ram_fail_at(bool enable, size_t idx)
{
    s_inject_ram_fail     = enable;
    s_inject_ram_fail_idx = idx;
}
#endif

KDI1_PRIV_FUNC uint32_t bsp_selftest_crc32_update(uint32_t crc_acc, const uint8_t *data, size_t len)
{
    uint32_t crc = crc_acc;

    if ((data != NULL) && (len > 0u)) {
        for (size_t i = 0u; i < len; i++) {
            crc ^= (uint32_t)data[i];
            for (uint32_t bit = 0u; bit < 8u; bit++) {
                uint32_t xor_poly = ((crc & 1u) != 0u) ? BSP_SELFTEST_CRC32_POLY : 0u;
                crc = (crc >> 1u) ^ xor_poly;
            }
        }
    }
    return crc;
}

KDI1_PRIV_FUNC bool bsp_selftest_cpu_alu(uint32_t seed)
{
    volatile uint32_t a = seed ^ 0x55AA33CCu;
    volatile uint32_t b = ~a;
    uint32_t sum = a + b;
    uint32_t xr  = a ^ b;
    uint32_t an  = a & b;
    uint32_t rot = (a << 4u) | (a >> 28u);
    uint32_t inv = (rot >> 4u) | (rot << 28u);

    uint32_t diff = (sum ^ 0xFFFFFFFFu) | (xr ^ 0xFFFFFFFFu) | an | (inv ^ a);
#if defined(KDI1_PLATFORM_TEST_HOOKS)
    if (s_inject_cpu_fail) {
        diff |= 1u;
    }
#endif
    return (diff == 0u);
}

KDI1_PRIV_FUNC bool bsp_selftest_flash_crc(const uint8_t *flash_base, size_t len, uint32_t expected_crc)
{
    bool ok = false;

    if ((flash_base != NULL) && (len > 0u)) {
        uint32_t acc = bsp_selftest_crc32_update(BSP_SELFTEST_CRC32_INIT, flash_base, len);
        ok = ((~acc) == expected_crc);
    }
    return ok;
}

KDI1_PRIV_FUNC bool bsp_selftest_ram_march_c(uint32_t *ram_words, size_t word_count)
{
    bool ok = false;

    if ((ram_words != NULL) && (word_count > 0u)) {
        volatile uint32_t *p = ram_words;
        ok = true;
        for (size_t i = 0u; i < word_count; i++) {
            uint32_t saved = p[i];
            uint32_t diff  = 0u;
            p[i] = 0x00000000u; diff |= p[i];
            p[i] = 0xFFFFFFFFu; diff |= ~p[i];
            p[i] = 0xAAAAAAAAu; diff |= (p[i] ^ 0xAAAAAAAAu);
            p[i] = 0x55555555u; diff |= (p[i] ^ 0x55555555u);
            p[i] = 0x00000000u; diff |= p[i];
            p[i] = saved;
#if defined(KDI1_PLATFORM_TEST_HOOKS)
            if (s_inject_ram_fail && (i == s_inject_ram_fail_idx)) {
                diff |= 1u;
            }
#endif
            if (diff != 0u) {
                ok = false;
                break;
            }
        }
    }
    return ok;
}

KDI1_PRIV_FUNC bool bsp_selftest_clock_xcheck(uint32_t hse_ticks,
                                              uint32_t lsi_ticks,
                                              uint32_t hse_hz,
                                              uint32_t lsi_min_hz,
                                              uint32_t lsi_max_hz)
{
    bool ok = false;

    if ((hse_ticks > 0u) && (lsi_ticks > 0u) && (hse_hz > 0u) &&
        (lsi_min_hz > 0u) && (lsi_min_hz <= lsi_max_hz)) {
        /* Estimated f_LSI = (lsi_ticks * hse_hz) / hse_ticks */
        uint64_t est_lsi = ((uint64_t)lsi_ticks * (uint64_t)hse_hz) / (uint64_t)hse_ticks;
        ok = (est_lsi >= (uint64_t)lsi_min_hz) && (est_lsi <= (uint64_t)lsi_max_hz);
    }
    return ok;
}

KDI1_PRIV_FUNC bool bsp_selftest_run_startup(const uint8_t *flash_base,
                                             size_t flash_len,
                                             uint32_t expected_crc,
                                             uint32_t *ram_words,
                                             size_t ram_word_count,
                                             uint32_t hse_ticks,
                                             uint32_t lsi_ticks,
                                             bsp_selftest_report_t *report)
{
    bsp_selftest_report_t r;

    r.cpu_alu_ok      = bsp_selftest_cpu_alu(0x13579BDFu);
    r.flash_crc_ok    = bsp_selftest_flash_crc(flash_base, flash_len, expected_crc);
    r.ram_march_c_ok  = bsp_selftest_ram_march_c(ram_words, ram_word_count);
    r.clock_xcheck_ok = bsp_selftest_clock_xcheck(hse_ticks, lsi_ticks,
                                                  BSP_CLK_KDI1_HSE_HZ,
                                                  BSP_LSI_MIN_HZ, BSP_LSI_MAX_HZ);
    r.all_passed      = r.cpu_alu_ok && r.flash_crc_ok && r.ram_march_c_ok && r.clock_xcheck_ok;

    s_startup_st = r.all_passed ? BSP_ST_PASS : BSP_ST_FAIL;
    if (report != NULL) {
        *report = r;
    }
    return r.all_passed;
}

KDI1_PRIV_FUNC void bsp_selftest_runtime_init(const uint8_t *flash_base,
                                              size_t flash_len,
                                              uint32_t expected_crc,
                                              uint32_t *ram_words,
                                              size_t ram_word_count)
{
    s_rt_ctx.flash_base    = flash_base;
    s_rt_ctx.flash_len     = flash_len;
    s_rt_ctx.flash_pos     = 0u;
    s_rt_ctx.flash_crc_acc = BSP_SELFTEST_CRC32_INIT;
    s_rt_ctx.expected_crc  = expected_crc;
    s_rt_ctx.ram_words     = ram_words;
    s_rt_ctx.ram_count     = ram_word_count;
    s_rt_ctx.ram_pos       = 0u;
    s_rt_ctx.initialized   = (flash_base != NULL) && (flash_len > 0u) &&
                             (ram_words != NULL) && (ram_word_count > 0u);
    s_runtime_st           = s_rt_ctx.initialized ? BSP_ST_PENDING : BSP_ST_FAIL;
}

KDI1_PRIV_FUNC bsp_st_status_t bsp_selftest_runtime_step(size_t flash_chunk_bytes,
                                                         size_t ram_chunk_words)
{
    if ((!s_rt_ctx.initialized) || (s_runtime_st == BSP_ST_FAIL) ||
        (flash_chunk_bytes == 0u) || (ram_chunk_words == 0u)) {
        s_runtime_st = BSP_ST_FAIL;
    } else {
        bool crc_bad = false;
        if (s_rt_ctx.flash_pos < s_rt_ctx.flash_len) {
            size_t rem = s_rt_ctx.flash_len - s_rt_ctx.flash_pos;
            size_t n   = (flash_chunk_bytes < rem) ? flash_chunk_bytes : rem;
            s_rt_ctx.flash_crc_acc = bsp_selftest_crc32_update(
                s_rt_ctx.flash_crc_acc, &s_rt_ctx.flash_base[s_rt_ctx.flash_pos], n);
            s_rt_ctx.flash_pos += n;
            if ((s_rt_ctx.flash_pos == s_rt_ctx.flash_len) &&
                ((~s_rt_ctx.flash_crc_acc) != s_rt_ctx.expected_crc)) {
                crc_bad = true;
                s_runtime_st = BSP_ST_FAIL;
            }
        }

        if (!crc_bad) {
            if (s_rt_ctx.ram_pos < s_rt_ctx.ram_count) {
                size_t rem = s_rt_ctx.ram_count - s_rt_ctx.ram_pos;
                size_t n   = (ram_chunk_words < rem) ? ram_chunk_words : rem;
                (void)bsp_selftest_ram_march_c(&s_rt_ctx.ram_words[s_rt_ctx.ram_pos], n);
                s_rt_ctx.ram_pos += n;
            }

            if ((s_rt_ctx.flash_pos == s_rt_ctx.flash_len) && (s_rt_ctx.ram_pos == s_rt_ctx.ram_count)) {
                s_runtime_st = BSP_ST_PASS;
                s_rt_ctx.flash_pos     = 0u;
                s_rt_ctx.flash_crc_acc = BSP_SELFTEST_CRC32_INIT;
                s_rt_ctx.ram_pos       = 0u;
            } else {
                s_runtime_st = BSP_ST_PENDING;
            }
        }
    }
    return s_runtime_st;
}

bool bsp_selftest_startup_passed(void)
{
    return (s_startup_st == BSP_ST_PASS);
}

bsp_st_status_t bsp_selftest_runtime_get_status(void)
{
    return s_runtime_st;
}
