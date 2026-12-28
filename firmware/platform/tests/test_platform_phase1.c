#if (defined(KDI1_TEST_HOOKS) || defined(KDI1_PLATFORM_TEST_HOOKS) || defined(PLATFORM_IWDG_DEBUG_FREEZE)) && defined(BUILD_PROFILE_RELEASE)
#error "WP1-P2-06/WP4-14: Test/stub TU must not compile with BUILD_PROFILE_RELEASE + test hooks"
#endif
#include "unity.h"
#include "bsp_config.h"
#include "bsp_mpu.h"
#include "bsp_clock.h"
#include "bsp_pins.h"
#include "bsp_config_block.h"
#include <string.h>

/* Test hooks declared in bsp_pins.c when KDI1_PLATFORM_TEST_HOOKS is defined */
void bsp_pins_test_reset_hooks(void);
void bsp_pins_test_set_lckr_fail(bool fail);
void bsp_pins_test_set_cfg_fail(bool fail);
uint32_t bsp_pins_test_get_lckr_log(uint32_t idx);
uint32_t bsp_pins_test_get_lckr_count(void);
void bsp_mpu_test_reset_trace(void);
uint32_t bsp_mpu_test_get_barrier_count(void);
uint32_t bsp_mpu_test_get_barrier_event(uint32_t idx);
uint32_t bsp_mpu_test_get_cleared_mask(void);

static uint32_t g_irq_save_calls    = 0u;
static uint32_t g_irq_restore_calls = 0u;
static uint32_t g_irq_restored_val  = 0u;
static bool     g_irq_masked        = false;

static uint32_t fake_irq_save(void)
{
    g_irq_save_calls++;
    g_irq_masked = true;
    return 0x5A5A5A5Au;
}

static void fake_irq_restore(uint32_t primask)
{
    g_irq_restore_calls++;
    g_irq_restored_val = primask;
    g_irq_masked = false;
}

void setUp(void)
{
    g_irq_save_calls    = 0u;
    g_irq_restore_calls = 0u;
    g_irq_restored_val  = 0u;
    g_irq_masked        = false;
    bsp_pins_test_reset_hooks();
}

void tearDown(void)
{
}

/* =========================== MPU TESTS =========================== */

static void test_mpu_static_table_valid_and_invariants(void)
{
    size_t count = 0u;
    const bsp_mpu_region_t *tbl = bsp_mpu_get_static_table(&count);
    TEST_ASSERT_NOT_NULL(tbl);
    TEST_ASSERT_EQUAL_UINT32(BSP_MPU_STATIC_REGION_COUNT, (uint32_t)count);
    TEST_ASSERT_TRUE(bsp_mpu_validate_table(tbl, count));
    TEST_ASSERT_EQUAL_PTR(tbl, bsp_mpu_get_static_table(NULL));

    /* L-26 R3/R5: Static table holds ONLY kernel-owned R13..R15 (R12 disabled; R0..R11 per-task) */
    TEST_ASSERT_EQUAL_UINT8(BSP_MPU_REGION_UNPRIV_FLASH, tbl[0].region_num);
    TEST_ASSERT_EQUAL_HEX32(0x08000000u, tbl[0].base_addr);
    TEST_ASSERT_EQUAL_UINT8(BSP_MPU_SIZE_512KB, tbl[0].size_enc);
    TEST_ASSERT_EQUAL_UINT8(BSP_MPU_AP_RO_ALL, tbl[0].ap);
    TEST_ASSERT_EQUAL_UINT8(0u, tbl[0].xn);

    TEST_ASSERT_EQUAL_UINT8(BSP_MPU_REGION_PRIV_FLASH, tbl[1].region_num);
    TEST_ASSERT_EQUAL_HEX32(0x08000000u, tbl[1].base_addr);
    TEST_ASSERT_EQUAL_UINT8(BSP_MPU_SIZE_32KB, tbl[1].size_enc);
    TEST_ASSERT_EQUAL_UINT8(BSP_MPU_AP_PRIV_RO, tbl[1].ap);
    TEST_ASSERT_EQUAL_UINT8(0u, tbl[1].xn);

    TEST_ASSERT_EQUAL_UINT8(BSP_MPU_REGION_PRIV_RAM, tbl[2].region_num);
    TEST_ASSERT_EQUAL_HEX32(0x20000000u, tbl[2].base_addr);
    TEST_ASSERT_EQUAL_UINT8(BSP_MPU_SIZE_16KB, tbl[2].size_enc);
    TEST_ASSERT_EQUAL_UINT8(BSP_MPU_AP_PRIV_RW, tbl[2].ap);
    TEST_ASSERT_EQUAL_UINT8(1u, tbl[2].xn);
    TEST_ASSERT_EQUAL_UINT8(1u, tbl[2].tex);
    TEST_ASSERT_EQUAL_UINT8(0u, tbl[2].c);
    TEST_ASSERT_EQUAL_UINT8(0u, tbl[2].b);
    TEST_ASSERT_EQUAL_UINT8(1u, tbl[2].s);
}

static void test_mpu_encode_and_negative_validation(void)
{
    bsp_mpu_region_t r = { 13u, 0x08000000u, BSP_MPU_SIZE_512KB, BSP_MPU_AP_RO_ALL, 0u, 0u, 1u, 0u, 0u, 0x00u };
    bsp_mpu_encoded_t enc;

    TEST_ASSERT_TRUE(bsp_mpu_encode_region(&r, &enc));
    TEST_ASSERT_EQUAL_HEX32(0x08000000u | BSP_MPU_RBAR_VALID_Msk | 13u, enc.rbar);
    TEST_ASSERT_EQUAL_HEX32((6u << 24u) | (1u << 17u) | (18u << 1u) | 1u, enc.rasr);

    TEST_ASSERT_FALSE(bsp_mpu_validate_region(NULL));
    TEST_ASSERT_FALSE(bsp_mpu_encode_region(&r, NULL));
    TEST_ASSERT_FALSE(bsp_mpu_encode_region(NULL, &enc));

    r.ap = BSP_MPU_AP_NO_ACCESS;         TEST_ASSERT_TRUE(bsp_mpu_validate_region(&r));
    r.ap = BSP_MPU_AP_PRIV_RW_UNPRIV_RO; TEST_ASSERT_TRUE(bsp_mpu_validate_region(&r));
    r.ap = BSP_MPU_AP_FULL_ACCESS;       TEST_ASSERT_TRUE(bsp_mpu_validate_region(&r));
    r.ap = 4u; TEST_ASSERT_FALSE(bsp_mpu_validate_region(&r));
    r.ap = 7u; TEST_ASSERT_FALSE(bsp_mpu_validate_region(&r));
    r.ap = BSP_MPU_AP_RO_ALL;

    r.region_num = 16u; TEST_ASSERT_FALSE(bsp_mpu_validate_region(&r)); r.region_num = 13u;
    r.size_enc   = 3u;  TEST_ASSERT_FALSE(bsp_mpu_validate_region(&r));
    r.size_enc   = 32u; TEST_ASSERT_FALSE(bsp_mpu_validate_region(&r)); r.size_enc = BSP_MPU_SIZE_512KB;
    r.xn         = 2u;  TEST_ASSERT_FALSE(bsp_mpu_validate_region(&r)); r.xn = 0u;
    r.tex        = 3u;  TEST_ASSERT_FALSE(bsp_mpu_validate_region(&r)); r.tex = 0u;
    r.c          = 2u;  TEST_ASSERT_FALSE(bsp_mpu_validate_region(&r)); r.c = 1u;
    r.b          = 2u;  TEST_ASSERT_FALSE(bsp_mpu_validate_region(&r)); r.b = 0u;
    r.s          = 2u;  TEST_ASSERT_FALSE(bsp_mpu_validate_region(&r)); r.s = 0u;

    r.tex = 1u; r.c = 0u; r.b = 1u; TEST_ASSERT_FALSE(bsp_mpu_validate_region(&r));
    r.tex = 1u; r.c = 1u; r.b = 0u; TEST_ASSERT_FALSE(bsp_mpu_validate_region(&r));
    r.tex = 1u; r.c = 1u; r.b = 1u; TEST_ASSERT_TRUE(bsp_mpu_validate_region(&r));
    r.tex = 2u; r.c = 0u; r.b = 0u; TEST_ASSERT_TRUE(bsp_mpu_validate_region(&r));
    r.tex = 2u; r.c = 1u; r.b = 0u; TEST_ASSERT_FALSE(bsp_mpu_validate_region(&r));
    r.tex = 2u; r.c = 0u; r.b = 1u; TEST_ASSERT_FALSE(bsp_mpu_validate_region(&r));
    r.tex = 0u; r.c = 1u; r.b = 0u;
    r.size_enc = 6u; r.srd = 0x01u; TEST_ASSERT_FALSE(bsp_mpu_validate_region(&r));
    r.srd = 0x00u; TEST_ASSERT_TRUE(bsp_mpu_validate_region(&r));

    r.size_enc = BSP_MPU_SIZE_512KB;
    r.base_addr = 0x08001000u; TEST_ASSERT_FALSE(bsp_mpu_validate_region(&r));
    r.size_enc = BSP_MPU_SIZE_4GB;
    r.base_addr = 0x00001000u; TEST_ASSERT_FALSE(bsp_mpu_validate_region(&r));
    r.base_addr = 0x00000000u; TEST_ASSERT_TRUE(bsp_mpu_validate_region(&r));
}

static void test_mpu_table_negative_and_init_regs(void)
{
    size_t count = 0u;
    const bsp_mpu_region_t *src = bsp_mpu_get_static_table(&count);
    bsp_mpu_region_t copy[BSP_MPU_STATIC_REGION_COUNT];
    memcpy(copy, src, sizeof(copy));

    TEST_ASSERT_FALSE(bsp_mpu_validate_table(NULL, count));
    TEST_ASSERT_FALSE(bsp_mpu_validate_table(copy, 0u));
    TEST_ASSERT_FALSE(bsp_mpu_validate_table(copy, count + 1u));

    /* Invalid region / region in R0..R12 rejected (L-26 R3/R4) */
    copy[0].region_num = 99u; TEST_ASSERT_FALSE(bsp_mpu_validate_table(copy, count)); memcpy(copy, src, sizeof(copy));
    copy[0].region_num = 12u; TEST_ASSERT_FALSE(bsp_mpu_validate_table(copy, count)); memcpy(copy, src, sizeof(copy));
    copy[0].region_num = 0u;  TEST_ASSERT_FALSE(bsp_mpu_validate_table(copy, count)); memcpy(copy, src, sizeof(copy));

    /* Duplicate region number */
    copy[1].region_num = copy[0].region_num; TEST_ASSERT_FALSE(bsp_mpu_validate_table(copy, count)); memcpy(copy, src, sizeof(copy));

    /* R13 invariants */
    copy[0].base_addr = 0x08080000u; TEST_ASSERT_FALSE(bsp_mpu_validate_table(copy, count)); memcpy(copy, src, sizeof(copy));
    copy[0].size_enc  = BSP_MPU_SIZE_1MB; TEST_ASSERT_FALSE(bsp_mpu_validate_table(copy, count)); memcpy(copy, src, sizeof(copy));
    copy[0].ap        = BSP_MPU_AP_PRIV_RO; TEST_ASSERT_FALSE(bsp_mpu_validate_table(copy, count)); memcpy(copy, src, sizeof(copy));
    copy[0].xn        = 1u; TEST_ASSERT_FALSE(bsp_mpu_validate_table(copy, count)); memcpy(copy, src, sizeof(copy));
    copy[0].srd       = 0x01u; TEST_ASSERT_FALSE(bsp_mpu_validate_table(copy, count)); memcpy(copy, src, sizeof(copy));

    /* R14 invariants */
    copy[1].base_addr = 0x08008000u; TEST_ASSERT_FALSE(bsp_mpu_validate_table(copy, count)); memcpy(copy, src, sizeof(copy));
    copy[1].size_enc  = BSP_MPU_SIZE_16KB; TEST_ASSERT_FALSE(bsp_mpu_validate_table(copy, count)); memcpy(copy, src, sizeof(copy));
    copy[1].ap        = BSP_MPU_AP_RO_ALL; TEST_ASSERT_FALSE(bsp_mpu_validate_table(copy, count)); memcpy(copy, src, sizeof(copy));
    copy[1].xn        = 1u; TEST_ASSERT_FALSE(bsp_mpu_validate_table(copy, count)); memcpy(copy, src, sizeof(copy));
    copy[1].srd       = 0x01u; TEST_ASSERT_FALSE(bsp_mpu_validate_table(copy, count)); memcpy(copy, src, sizeof(copy));

    /* R15 invariants */
    copy[2].base_addr = 0x20004000u; TEST_ASSERT_FALSE(bsp_mpu_validate_table(copy, count)); memcpy(copy, src, sizeof(copy));
    copy[2].size_enc  = BSP_MPU_SIZE_32KB; TEST_ASSERT_FALSE(bsp_mpu_validate_table(copy, count)); memcpy(copy, src, sizeof(copy));
    copy[2].ap        = BSP_MPU_AP_FULL_ACCESS; TEST_ASSERT_FALSE(bsp_mpu_validate_table(copy, count)); memcpy(copy, src, sizeof(copy));
    copy[2].tex       = 0u; TEST_ASSERT_FALSE(bsp_mpu_validate_table(copy, count)); memcpy(copy, src, sizeof(copy));
    copy[2].c         = 1u; copy[2].b = 1u; TEST_ASSERT_FALSE(bsp_mpu_validate_table(copy, count)); memcpy(copy, src, sizeof(copy));
    copy[2].s         = 0u; TEST_ASSERT_FALSE(bsp_mpu_validate_table(copy, count)); memcpy(copy, src, sizeof(copy));
    copy[2].xn        = 0u; TEST_ASSERT_FALSE(bsp_mpu_validate_table(copy, count)); memcpy(copy, src, sizeof(copy));
    copy[2].srd       = 0x01u; TEST_ASSERT_FALSE(bsp_mpu_validate_table(copy, count)); memcpy(copy, src, sizeof(copy));

    /* Register programming on fake MPU block (R0..R15 cleared, R13..R15 programmed, ENABLE|PRIVDEFENA) */
    bsp_mpu_regs_t fake_mpu;
    memset(&fake_mpu, 0, sizeof(fake_mpu));
    TEST_ASSERT_FALSE(bsp_mpu_init_regs(NULL, src, count));
    TEST_ASSERT_FALSE(bsp_mpu_init_regs(&fake_mpu, NULL, count));

    bsp_mpu_test_reset_trace();
    TEST_ASSERT_FALSE(bsp_mpu_is_supervision_priv_sealed());
    TEST_ASSERT_TRUE(bsp_mpu_init_regs(&fake_mpu, src, count));
    TEST_ASSERT_EQUAL_HEX32(BSP_MPU_CTRL_ENABLE_Msk | BSP_MPU_CTRL_PRIVDEFENA_Msk, fake_mpu.CTRL);
    TEST_ASSERT_EQUAL_UINT32(BSP_MPU_REGION_PRIV_RAM, fake_mpu.RNR);
    TEST_ASSERT_EQUAL_HEX32(0xFFFFu, bsp_mpu_test_get_cleared_mask());
    TEST_ASSERT_EQUAL_UINT32(3u, bsp_mpu_test_get_barrier_count());
    TEST_ASSERT_EQUAL_UINT32(1u, bsp_mpu_test_get_barrier_event(0u));
    TEST_ASSERT_EQUAL_UINT32(1u, bsp_mpu_test_get_barrier_event(1u));
    TEST_ASSERT_EQUAL_UINT32(2u, bsp_mpu_test_get_barrier_event(2u));
    TEST_ASSERT_EQUAL_UINT32(0u, bsp_mpu_test_get_barrier_event(4u));

    /* Seal supervision_priv (NULL rejected; valid MPU latches seal on R15) */
    TEST_ASSERT_FALSE(bsp_mpu_seal_supervision_priv_regs(NULL));
    TEST_ASSERT_TRUE(bsp_mpu_seal_supervision_priv_regs(&fake_mpu));
    TEST_ASSERT_TRUE(bsp_mpu_is_supervision_priv_sealed());
    TEST_ASSERT_EQUAL_UINT32(BSP_MPU_REGION_PRIV_RAM, fake_mpu.RNR);
}

/* =========================== CLOCK TESTS =========================== */

static void test_clock_kdi1_nominal_400mhz_and_pll2q_80mhz(void)
{
    const bsp_clock_cfg_t *cfg = bsp_clock_get_kdi1_cfg();
    bsp_clock_freqs_t freqs;
    memset(&freqs, 0, sizeof(freqs));

    TEST_ASSERT_TRUE(bsp_clock_compute_and_validate(cfg, &freqs));
    TEST_ASSERT_EQUAL_UINT32(5000000u,   freqs.pll1_ref_hz);
    TEST_ASSERT_EQUAL_UINT32(800000000u, freqs.pll1_vco_hz);
    TEST_ASSERT_EQUAL_UINT32(400000000u, freqs.sysclk_hz);
    TEST_ASSERT_EQUAL_UINT32(400000000u, freqs.cpu_hz);
    TEST_ASSERT_EQUAL_UINT32(200000000u, freqs.axi_hz);
    TEST_ASSERT_EQUAL_UINT32(200000000u, freqs.hclk_hz);
    TEST_ASSERT_EQUAL_UINT32(100000000u, freqs.pclk1_hz);
    TEST_ASSERT_EQUAL_UINT32(100000000u, freqs.pclk2_hz);
    TEST_ASSERT_EQUAL_UINT32(100000000u, freqs.pclk3_hz);
    TEST_ASSERT_EQUAL_UINT32(100000000u, freqs.pclk4_hz);
    TEST_ASSERT_EQUAL_UINT32(5000000u,   freqs.pll2_ref_hz);
    TEST_ASSERT_EQUAL_UINT32(320000000u, freqs.pll2_vco_hz);
    TEST_ASSERT_EQUAL_UINT32(80000000u,  freqs.pll2_q_hz);
}

static void test_clock_validation_boundaries_and_rejections(void)
{
    bsp_clock_cfg_t cfg = *bsp_clock_get_kdi1_cfg();
    bsp_clock_freqs_t freqs;

    /* NULL args */
    TEST_ASSERT_FALSE(bsp_clock_compute_and_validate(NULL, &freqs));
    TEST_ASSERT_FALSE(bsp_clock_compute_and_validate(&cfg, NULL));

    /* WP1-13: Non-divisible hse_hz / divm rejected (no integer truncation; 25M % 3 != 0) */
    cfg.divm1 = 3u; TEST_ASSERT_FALSE(bsp_clock_compute_and_validate(&cfg, &freqs));
    cfg = *bsp_clock_get_kdi1_cfg();
    cfg.divm2 = 3u; TEST_ASSERT_FALSE(bsp_clock_compute_and_validate(&cfg, &freqs));
    cfg = *bsp_clock_get_kdi1_cfg();

    /* HSE out of range */
    cfg.hse_hz = 3000000u;  TEST_ASSERT_FALSE(bsp_clock_compute_and_validate(&cfg, &freqs));
    cfg.hse_hz = 51000000u; TEST_ASSERT_FALSE(bsp_clock_compute_and_validate(&cfg, &freqs));
    cfg = *bsp_clock_get_kdi1_cfg();

    /* DIVP1 odd > 1 prohibited (RM0468 Section 8.7.12), DIVP1 == 1 allowed if <= 400 MHz */
    cfg.divp1 = 3u; TEST_ASSERT_FALSE(bsp_clock_compute_and_validate(&cfg, &freqs));
    cfg.divn1 = 80u; cfg.divp1 = 1u; /* VCO=400, SYSCLK=400 */
    TEST_ASSERT_TRUE(bsp_clock_compute_and_validate(&cfg, &freqs));
    cfg = *bsp_clock_get_kdi1_cfg();

    /* Invalid divider bounds (PLL1 & PLL2) */
    cfg.divm1 = 0u;   TEST_ASSERT_FALSE(bsp_clock_compute_and_validate(&cfg, &freqs));
    cfg.divm1 = 64u;  TEST_ASSERT_FALSE(bsp_clock_compute_and_validate(&cfg, &freqs)); cfg.divm1 = 5u;
    cfg.divn1 = 3u;   TEST_ASSERT_FALSE(bsp_clock_compute_and_validate(&cfg, &freqs));
    cfg.divn1 = 513u; TEST_ASSERT_FALSE(bsp_clock_compute_and_validate(&cfg, &freqs)); cfg.divn1 = 160u;
    cfg.divp1 = 0u;   TEST_ASSERT_FALSE(bsp_clock_compute_and_validate(&cfg, &freqs));
    cfg.divp1 = 130u; TEST_ASSERT_FALSE(bsp_clock_compute_and_validate(&cfg, &freqs)); cfg.divp1 = 2u;
    cfg.divq1 = 0u;   TEST_ASSERT_FALSE(bsp_clock_compute_and_validate(&cfg, &freqs));
    cfg.divq1 = 129u; TEST_ASSERT_FALSE(bsp_clock_compute_and_validate(&cfg, &freqs)); cfg.divq1 = 4u;
    cfg.divr1 = 0u;   TEST_ASSERT_FALSE(bsp_clock_compute_and_validate(&cfg, &freqs));
    cfg.divr1 = 129u; TEST_ASSERT_FALSE(bsp_clock_compute_and_validate(&cfg, &freqs)); cfg.divr1 = 2u;

    cfg.divm2 = 0u;   TEST_ASSERT_FALSE(bsp_clock_compute_and_validate(&cfg, &freqs));
    cfg.divm2 = 64u;  TEST_ASSERT_FALSE(bsp_clock_compute_and_validate(&cfg, &freqs)); cfg.divm2 = 5u;
    cfg.divn2 = 3u;   TEST_ASSERT_FALSE(bsp_clock_compute_and_validate(&cfg, &freqs));
    cfg.divn2 = 513u; TEST_ASSERT_FALSE(bsp_clock_compute_and_validate(&cfg, &freqs)); cfg.divn2 = 64u;
    cfg.divp2 = 0u;   TEST_ASSERT_FALSE(bsp_clock_compute_and_validate(&cfg, &freqs));
    cfg.divp2 = 129u; TEST_ASSERT_FALSE(bsp_clock_compute_and_validate(&cfg, &freqs)); cfg.divp2 = 2u;
    cfg.divq2 = 0u;   TEST_ASSERT_FALSE(bsp_clock_compute_and_validate(&cfg, &freqs));
    cfg.divq2 = 129u; TEST_ASSERT_FALSE(bsp_clock_compute_and_validate(&cfg, &freqs)); cfg.divq2 = 4u;
    cfg.divr2 = 0u;   TEST_ASSERT_FALSE(bsp_clock_compute_and_validate(&cfg, &freqs));
    cfg.divr2 = 129u; TEST_ASSERT_FALSE(bsp_clock_compute_and_validate(&cfg, &freqs)); cfg.divr2 = 2u;

    /* Invalid prescalers & all valid prescalers (1, 2, 4, 8, 16) */
    cfg.d1cpre_div = 3u; TEST_ASSERT_FALSE(bsp_clock_compute_and_validate(&cfg, &freqs)); cfg.d1cpre_div = 1u;
    cfg.hpre_div   = 3u; TEST_ASSERT_FALSE(bsp_clock_compute_and_validate(&cfg, &freqs)); cfg.hpre_div   = 2u;
    cfg.d1ppre_div = 3u; TEST_ASSERT_FALSE(bsp_clock_compute_and_validate(&cfg, &freqs)); cfg.d1ppre_div = 2u;
    cfg.d2ppre1_div= 3u; TEST_ASSERT_FALSE(bsp_clock_compute_and_validate(&cfg, &freqs)); cfg.d2ppre1_div= 2u;
    cfg.d2ppre2_div= 3u; TEST_ASSERT_FALSE(bsp_clock_compute_and_validate(&cfg, &freqs)); cfg.d2ppre2_div= 2u;
    cfg.d3ppre_div = 3u; TEST_ASSERT_FALSE(bsp_clock_compute_and_validate(&cfg, &freqs)); cfg.d3ppre_div = 2u;

    /* Exercise prescalers 4, 8, 16 and lower AXI flash ranges (<=67 MHz, <=133 MHz) */
    cfg.d1cpre_div = 4u; cfg.hpre_div = 2u; /* AXI = 50 MHz <= 67 -> 0 WS valid */
    cfg.d1ppre_div = 1u; cfg.d2ppre1_div = 4u; cfg.d2ppre2_div = 8u; cfg.d3ppre_div = 16u;
    cfg.flash_latency = 0u; cfg.flash_wrhighfreq = 0u;
    TEST_ASSERT_TRUE(bsp_clock_compute_and_validate(&cfg, &freqs));

    cfg.d1cpre_div = 2u; cfg.hpre_div = 2u; /* AXI = 100 MHz <= 133 -> 1 WS valid */
    cfg.flash_latency = 1u; cfg.flash_wrhighfreq = 1u;
    TEST_ASSERT_TRUE(bsp_clock_compute_and_validate(&cfg, &freqs));

    cfg.d1cpre_div = 8u; cfg.hpre_div = 16u;
    TEST_ASSERT_TRUE(bsp_clock_compute_and_validate(&cfg, &freqs));
    cfg = *bsp_clock_get_kdi1_cfg();

    /* PLL ref out of [2, 16] MHz */
    cfg.divm1 = 25u; TEST_ASSERT_FALSE(bsp_clock_compute_and_validate(&cfg, &freqs)); /* 1 MHz < 2 */
    cfg.hse_hz = 40000000u; cfg.divm1 = 2u; /* 20 MHz > 16 */
    TEST_ASSERT_FALSE(bsp_clock_compute_and_validate(&cfg, &freqs));
    cfg = *bsp_clock_get_kdi1_cfg();
    cfg.divm2 = 25u; TEST_ASSERT_FALSE(bsp_clock_compute_and_validate(&cfg, &freqs));
    cfg.hse_hz = 40000000u; cfg.divm2 = 2u;
    TEST_ASSERT_FALSE(bsp_clock_compute_and_validate(&cfg, &freqs));
    cfg = *bsp_clock_get_kdi1_cfg();

    /* VCO out of [192, 836] MHz */
    cfg.divn1 = 30u;  TEST_ASSERT_FALSE(bsp_clock_compute_and_validate(&cfg, &freqs)); /* 150 < 192 */
    cfg.divn1 = 168u; TEST_ASSERT_FALSE(bsp_clock_compute_and_validate(&cfg, &freqs)); /* 840 > 836 */
    cfg.divn1 = 160u;
    cfg.divn2 = 30u;  TEST_ASSERT_FALSE(bsp_clock_compute_and_validate(&cfg, &freqs));
    cfg.divn2 = 168u; TEST_ASSERT_FALSE(bsp_clock_compute_and_validate(&cfg, &freqs));
    cfg = *bsp_clock_get_kdi1_cfg();

    /* Overclocking VOS1 limits: SYSCLK > 400, AXI > 200, PCLK1..4 > 100, PLL2Q > 400 */
    cfg.divn1 = 164u; /* VCO=820, SYSCLK=410 > 400 */
    TEST_ASSERT_FALSE(bsp_clock_compute_and_validate(&cfg, &freqs));
    cfg = *bsp_clock_get_kdi1_cfg();
    cfg.hpre_div = 1u; /* AXI = 400 > 200 */
    TEST_ASSERT_FALSE(bsp_clock_compute_and_validate(&cfg, &freqs));
    cfg = *bsp_clock_get_kdi1_cfg();
    cfg.d2ppre1_div = 1u; TEST_ASSERT_FALSE(bsp_clock_compute_and_validate(&cfg, &freqs)); cfg.d2ppre1_div = 2u;
    cfg.d2ppre2_div = 1u; TEST_ASSERT_FALSE(bsp_clock_compute_and_validate(&cfg, &freqs)); cfg.d2ppre2_div = 2u;
    cfg.d1ppre_div  = 1u; TEST_ASSERT_FALSE(bsp_clock_compute_and_validate(&cfg, &freqs)); cfg.d1ppre_div  = 2u;
    cfg.d3ppre_div  = 1u; TEST_ASSERT_FALSE(bsp_clock_compute_and_validate(&cfg, &freqs)); cfg.d3ppre_div  = 2u;
    cfg.divn2 = 164u; cfg.divq2 = 2u; /* 820 / 2 = 410 > 400 */
    TEST_ASSERT_FALSE(bsp_clock_compute_and_validate(&cfg, &freqs));
    cfg = *bsp_clock_get_kdi1_cfg();

    /* Flash latency / WRHIGHFREQ too low or out of range at 200 MHz */
    cfg.flash_latency = 1u;    TEST_ASSERT_FALSE(bsp_clock_compute_and_validate(&cfg, &freqs));
    cfg.flash_latency = 8u;    TEST_ASSERT_FALSE(bsp_clock_compute_and_validate(&cfg, &freqs));
    cfg.flash_latency = 2u;
    cfg.flash_wrhighfreq = 1u; TEST_ASSERT_FALSE(bsp_clock_compute_and_validate(&cfg, &freqs));
    cfg.flash_wrhighfreq = 4u; TEST_ASSERT_FALSE(bsp_clock_compute_and_validate(&cfg, &freqs));
}

static void test_clock_init_regs_and_timeouts(void)
{
    bsp_pwr_regs_t   pwr;
    bsp_flash_regs_t flash;
    bsp_rcc_regs_t   rcc;
    const bsp_clock_cfg_t *cfg = bsp_clock_get_kdi1_cfg();

    /* NULL checks */
    memset(&pwr, 0, sizeof(pwr));
    memset(&flash, 0, sizeof(flash));
    memset(&rcc, 0, sizeof(rcc));
    TEST_ASSERT_FALSE(bsp_clock_init_regs(NULL, &flash, &rcc, cfg));
    TEST_ASSERT_FALSE(bsp_clock_init_regs(&pwr, NULL, &rcc, cfg));
    TEST_ASSERT_FALSE(bsp_clock_init_regs(&pwr, &flash, NULL, cfg));
    TEST_ASSERT_FALSE(bsp_clock_init_regs(&pwr, &flash, &rcc, NULL));

    /* Happy path: pre-set ready flags in fake registers */
    pwr.CSR1 = BSP_PWR_CSR1_ACTVOSRDY_Msk;
    pwr.D3CR = BSP_PWR_D3CR_VOSRDY_Msk;
    rcc.CR   = BSP_RCC_CR_HSERDY_Msk | BSP_RCC_CR_HSI48RDY_Msk |
               BSP_RCC_CR_PLL1RDY_Msk | BSP_RCC_CR_PLL2RDY_Msk;
    rcc.CFGR = BSP_RCC_CFGR_SWS_PLL1;

    TEST_ASSERT_TRUE(bsp_clock_init_regs(&pwr, &flash, &rcc, cfg));
    TEST_ASSERT_EQUAL_HEX32(BSP_PWR_CR3_LDOEN_Msk, pwr.CR3);
    TEST_ASSERT_EQUAL_HEX32(BSP_PWR_D3CR_VOS1_Val, pwr.D3CR & BSP_PWR_D3CR_VOS_Msk);
    TEST_ASSERT_EQUAL_HEX32((2u << 4u) | 2u, flash.ACR & 0x3Fu);
    TEST_ASSERT_EQUAL_HEX32(BSP_RCC_D2CCIP1R_FDCANSEL_PLL2Q, rcc.D2CCIP1R & BSP_RCC_D2CCIP1R_FDCANSEL_Msk);
    TEST_ASSERT_EQUAL_HEX32(BSP_RCC_CFGR_SW_PLL1, rcc.CFGR & BSP_RCC_CFGR_SW_Msk);

    /* Exercise other PLL RGE bands (2-4 MHz and 8-16 MHz) in init_regs */
    bsp_clock_cfg_t alt = *cfg;
    alt.hse_hz = 24000000u;
    alt.divm1  = 8u;  alt.divn1 = 200u; /* ref1 = 3 MHz (RGE=1), VCO=600, SYSCLK=300 */
    alt.divm2  = 2u;  alt.divn2 = 40u;  /* ref2 = 12 MHz (RGE=3), VCO=480, Q2=120 */
    rcc.CR = BSP_RCC_CR_HSERDY_Msk | BSP_RCC_CR_HSI48RDY_Msk | BSP_RCC_CR_PLL1RDY_Msk | BSP_RCC_CR_PLL2RDY_Msk | BSP_RCC_CR_HSEBYP_Msk;
    TEST_ASSERT_TRUE(bsp_clock_init_regs(&pwr, &flash, &rcc, &alt));
    TEST_ASSERT_EQUAL_HEX32(0u, rcc.CR & BSP_RCC_CR_HSEBYP_Msk); /* WP1-13: HSEBYP cleared */
    rcc.CR = BSP_RCC_CR_HSERDY_Msk | BSP_RCC_CR_HSI48RDY_Msk | BSP_RCC_CR_PLL1RDY_Msk | BSP_RCC_CR_PLL2RDY_Msk;

    /* Timeout failure tests for each ready flag */
    pwr.CSR1 = 0u;
    TEST_ASSERT_FALSE(bsp_clock_init_regs(&pwr, &flash, &rcc, cfg));
    pwr.CSR1 = BSP_PWR_CSR1_ACTVOSRDY_Msk;

    pwr.D3CR = 0u;
    TEST_ASSERT_FALSE(bsp_clock_init_regs(&pwr, &flash, &rcc, cfg));
    pwr.D3CR = BSP_PWR_D3CR_VOSRDY_Msk;

    rcc.CR = BSP_RCC_CR_HSI48RDY_Msk | BSP_RCC_CR_PLL1RDY_Msk | BSP_RCC_CR_PLL2RDY_Msk;
    TEST_ASSERT_FALSE(bsp_clock_init_regs(&pwr, &flash, &rcc, cfg));

    rcc.CR = BSP_RCC_CR_HSERDY_Msk | BSP_RCC_CR_PLL1RDY_Msk | BSP_RCC_CR_PLL2RDY_Msk;
    TEST_ASSERT_FALSE(bsp_clock_init_regs(&pwr, &flash, &rcc, cfg));

    rcc.CR = BSP_RCC_CR_HSERDY_Msk | BSP_RCC_CR_HSI48RDY_Msk | BSP_RCC_CR_PLL2RDY_Msk;
    TEST_ASSERT_FALSE(bsp_clock_init_regs(&pwr, &flash, &rcc, cfg));

    rcc.CR = BSP_RCC_CR_HSERDY_Msk | BSP_RCC_CR_HSI48RDY_Msk | BSP_RCC_CR_PLL1RDY_Msk;
    TEST_ASSERT_FALSE(bsp_clock_init_regs(&pwr, &flash, &rcc, cfg));

    rcc.CR = BSP_RCC_CR_HSERDY_Msk | BSP_RCC_CR_HSI48RDY_Msk |
             BSP_RCC_CR_PLL1RDY_Msk | BSP_RCC_CR_PLL2RDY_Msk;
    rcc.CFGR = 0u;
    TEST_ASSERT_FALSE(bsp_clock_init_regs(&pwr, &flash, &rcc, cfg));
}

/* =========================== GPIO & ED-11 LCKR TESTS =========================== */

static void test_pins_safe_state_and_ed11_lckr_sequence(void)
{
    bsp_gpio_regs_t pa, pb, pc, pd, pe;
    memset(&pa, 0, sizeof(pa));
    memset(&pb, 0, sizeof(pb));
    memset(&pc, 0, sizeof(pc));
    memset(&pd, 0, sizeof(pd));
    memset(&pe, 0, sizeof(pe));

    const bsp_gpio_bank_t bank = { &pa, &pb, &pc, &pd, &pe };
    const bsp_irq_ops_t   ops  = { fake_irq_save, fake_irq_restore };

    TEST_ASSERT_TRUE(bsp_pins_init_regs(&bank, &ops));

    /* ED-11: PRIMASK saved once, restored once with saved value */
    TEST_ASSERT_EQUAL_UINT32(1u, g_irq_save_calls);
    TEST_ASSERT_EQUAL_UINT32(1u, g_irq_restore_calls);
    TEST_ASSERT_EQUAL_HEX32(0x5A5A5A5Au, g_irq_restored_val);
    TEST_ASSERT_FALSE(g_irq_masked);

    /* Port D: PD3 LV_EN preset LOW (bit 19), PD2 CAN_STB preset HIGH (bit 2) */
    TEST_ASSERT_EQUAL_HEX32((1u << 2u) | (1u << 19u), pd.BSRR);
    TEST_ASSERT_EQUAL_UINT32(1u, (pd.MODER >> (2u * 2u)) & 3u); /* PD2 Output */
    TEST_ASSERT_EQUAL_UINT32(1u, (pd.MODER >> (3u * 2u)) & 3u); /* PD3 Output */
    TEST_ASSERT_EQUAL_UINT32(2u, (pd.MODER >> (0u * 2u)) & 3u); /* PD0 AF */
    TEST_ASSERT_EQUAL_UINT32(2u, (pd.MODER >> (1u * 2u)) & 3u); /* PD1 AF */
    TEST_ASSERT_EQUAL_HEX32((9u << 0u) | (9u << 4u), pd.AFRL);  /* PD0/PD1 AF9 FDCAN1 */
    TEST_ASSERT_EQUAL_HEX32((7u << 0u) | (7u << 4u), pd.AFRH);  /* PD8/PD9 AF7 USART3 */

#if (KDI1_BOARD_REV_D != 0)
    /* Rev D: PD5 OV_FAULT_MCU = Input (0b00) */
    TEST_ASSERT_EQUAL_UINT32(0u, (pd.MODER >> (5u * 2u)) & 3u);
#else
    /* Rev C: PD5 NC = Analog (0b11) */
    TEST_ASSERT_EQUAL_UINT32(3u, (pd.MODER >> (5u * 2u)) & 3u);
#endif

    /* RM0468 Section 11.4.8 exact 3-write LCKR sequence & active lock */
    TEST_ASSERT_EQUAL_UINT32(3u, bsp_pins_test_get_lckr_count());
    TEST_ASSERT_EQUAL_HEX32(0x0001FFFFu, bsp_pins_test_get_lckr_log(0u));
    TEST_ASSERT_EQUAL_HEX32(0x0000FFFFu, bsp_pins_test_get_lckr_log(1u));
    TEST_ASSERT_EQUAL_HEX32(0x0001FFFFu, bsp_pins_test_get_lckr_log(2u));
    TEST_ASSERT_EQUAL_HEX32(0x0001FFFFu, pd.LCKR);

    /* Port A: PA0/PA6 Analog, PA13/PA14 SWD AF0 PU/PD */
    TEST_ASSERT_EQUAL_UINT32(3u, (pa.MODER >> (0u * 2u)) & 3u);
    TEST_ASSERT_EQUAL_UINT32(3u, (pa.MODER >> (6u * 2u)) & 3u);
    TEST_ASSERT_EQUAL_UINT32(1u, (pa.PUPDR >> (13u * 2u)) & 3u);
    TEST_ASSERT_EQUAL_UINT32(2u, (pa.PUPDR >> (14u * 2u)) & 3u);

    /* Port B: PB0 open-drain preset LOW, PB1 Input */
    TEST_ASSERT_EQUAL_HEX32(1u << 16u, pb.BSRR);
    TEST_ASSERT_EQUAL_HEX32(1u << 0u,  pb.OTYPER);
    TEST_ASSERT_EQUAL_UINT32(0u, (pb.MODER >> (1u * 2u)) & 3u);

    /* Port E: PE2/3/4 EXT_GPIO inputs with NO pull; PE5/6 LEDs preset LOW */
    TEST_ASSERT_EQUAL_UINT32(0u, (pe.MODER >> (2u * 2u)) & 3u);
    TEST_ASSERT_EQUAL_UINT32(0u, (pe.MODER >> (3u * 2u)) & 3u);
    TEST_ASSERT_EQUAL_UINT32(0u, (pe.MODER >> (4u * 2u)) & 3u);
    TEST_ASSERT_EQUAL_HEX32(0u, pe.PUPDR);
    TEST_ASSERT_EQUAL_HEX32((1u << 21u) | (1u << 22u), pe.BSRR);
}

static void test_pins_negative_and_lckr_failure(void)
{
    bsp_gpio_regs_t pa, pb, pc, pd, pe;
    memset(&pa, 0, sizeof(pa));
    memset(&pb, 0, sizeof(pb));
    memset(&pc, 0, sizeof(pc));
    memset(&pd, 0, sizeof(pd));
    memset(&pe, 0, sizeof(pe));

    const bsp_irq_ops_t ops = { fake_irq_save, fake_irq_restore };
    const bsp_gpio_bank_t good = { &pa, &pb, &pc, &pd, &pe };

    /* NULL bank / irq_ops / individual port pointers */
    TEST_ASSERT_FALSE(bsp_pins_init_regs(NULL, &ops));
    TEST_ASSERT_FALSE(bsp_pins_init_regs(&good, NULL));

    const bsp_irq_ops_t no_save = { NULL, fake_irq_restore };
    const bsp_irq_ops_t no_rest = { fake_irq_save, NULL };
    TEST_ASSERT_FALSE(bsp_pins_init_regs(&good, &no_save));
    TEST_ASSERT_FALSE(bsp_pins_init_regs(&good, &no_rest));

    bsp_gpio_bank_t bad = good;
    bad.gpioa = NULL; TEST_ASSERT_FALSE(bsp_pins_init_regs(&bad, &ops)); bad = good;
    bad.gpiob = NULL; TEST_ASSERT_FALSE(bsp_pins_init_regs(&bad, &ops)); bad = good;
    bad.gpioc = NULL; TEST_ASSERT_FALSE(bsp_pins_init_regs(&bad, &ops)); bad = good;
    bad.gpiod = NULL; TEST_ASSERT_FALSE(bsp_pins_init_regs(&bad, &ops)); bad = good;
    bad.gpioe = NULL; TEST_ASSERT_FALSE(bsp_pins_init_regs(&bad, &ops));

    /* bsp_gpio_lock_port invalid args */
    TEST_ASSERT_FALSE(bsp_gpio_lock_port(NULL, BSP_GPIO_LCKR_ALL_PINS));
    TEST_ASSERT_FALSE(bsp_gpio_lock_port(&pd, 0u));
    TEST_ASSERT_FALSE(bsp_gpio_lock_port(&pd, 0x00010000u));

    /* Injected hardware LCKR abort -> returns false and restores PRIMASK */
    bsp_pins_test_set_lckr_fail(true);
    TEST_ASSERT_FALSE(bsp_pins_init_regs(&good, &ops));
    TEST_ASSERT_EQUAL_UINT32(1u, g_irq_save_calls);
    TEST_ASSERT_EQUAL_UINT32(1u, g_irq_restore_calls);
    TEST_ASSERT_FALSE(g_irq_masked);

    /* Injected config readback mismatch -> returns false and restores PRIMASK */
    bsp_pins_test_reset_hooks();
    g_irq_save_calls = 0u;
    g_irq_restore_calls = 0u;
    bsp_pins_test_set_cfg_fail(true);
    TEST_ASSERT_FALSE(bsp_pins_init_regs(&good, &ops));
    TEST_ASSERT_EQUAL_UINT32(1u, g_irq_save_calls);
    TEST_ASSERT_EQUAL_UINT32(1u, g_irq_restore_calls);

    /* Direct bsp_gpio_verify_cfg_regs mismatch & NULL tests (incl. OSPEEDR per WP1-10) */
    bsp_gpio_cfg_expect_t exp = { 0x11u, 0x22u, 0x66u, 0x33u, 0x44u, 0x55u };
    pd.MODER = 0x11u; pd.OTYPER = 0x22u; pd.OSPEEDR = 0x66u; pd.PUPDR = 0x33u; pd.AFRL = 0x44u; pd.AFRH = 0x55u;
    TEST_ASSERT_FALSE(bsp_gpio_verify_cfg_regs(NULL, &exp));
    TEST_ASSERT_FALSE(bsp_gpio_verify_cfg_regs(&pd, NULL));
    TEST_ASSERT_TRUE(bsp_gpio_verify_cfg_regs(&pd, &exp));
    pd.MODER  ^= 1u; TEST_ASSERT_FALSE(bsp_gpio_verify_cfg_regs(&pd, &exp)); pd.MODER  ^= 1u;
    pd.OTYPER ^= 1u; TEST_ASSERT_FALSE(bsp_gpio_verify_cfg_regs(&pd, &exp)); pd.OTYPER ^= 1u;
    pd.OSPEEDR ^= 1u; TEST_ASSERT_FALSE(bsp_gpio_verify_cfg_regs(&pd, &exp)); pd.OSPEEDR ^= 1u;
    pd.PUPDR  ^= 1u; TEST_ASSERT_FALSE(bsp_gpio_verify_cfg_regs(&pd, &exp)); pd.PUPDR  ^= 1u;
    pd.AFRL   ^= 1u; TEST_ASSERT_FALSE(bsp_gpio_verify_cfg_regs(&pd, &exp)); pd.AFRL   ^= 1u;
    pd.AFRH   ^= 1u; TEST_ASSERT_FALSE(bsp_gpio_verify_cfg_regs(&pd, &exp)); pd.AFRH   ^= 1u;

    /* Out-of-range test hook index returns 0 */
    TEST_ASSERT_EQUAL_HEX32(0u, bsp_pins_test_get_lckr_log(3u));
}

static void test_flash_config_block_layout_v1_3(void)
{
    TEST_ASSERT_EQUAL_UINT32(64u, (uint32_t)sizeof(bsp_flash_cfg_block_t));
    TEST_ASSERT_EQUAL_UINT32(0x080E0000u, BSP_FLASH_CFG_BASE_ADDR);
    TEST_ASSERT_EQUAL_UINT32(32u, BSP_FLASH_CFG_WORD_ALIGN);
    TEST_ASSERT_EQUAL_UINT32(8u, (uint32_t)offsetof(bsp_flash_cfg_block_t, vbat_gain_ppm));
    TEST_ASSERT_EQUAL_UINT32(60u, (uint32_t)offsetof(bsp_flash_cfg_block_t, crc32));
}


static void test_mpu_seal_r9_and_hse_css_nmi(void)
{
    bsp_mpu_regs_t mpu;
    memset(&mpu, 0, sizeof(mpu));
    TEST_ASSERT_FALSE(bsp_mpu_seal_supervision_priv_regs(NULL));
    TEST_ASSERT_TRUE(bsp_mpu_seal_supervision_priv_regs(&mpu));
    TEST_ASSERT_EQUAL_UINT32(BSP_MPU_REGION_PRIV_RAM, mpu.RNR);
    /* L-26 R5: R15 holds .msp_stack + .privileged_data + .kdi1_supervision_priv (AP_PRIV_RW=1u, XN=1u) */
    TEST_ASSERT_EQUAL_UINT32((uint32_t)BSP_MPU_AP_PRIV_RW, (mpu.RASR >> 24u) & 0x7u);
    TEST_ASSERT_EQUAL_UINT32(1u, (mpu.RASR >> 28u) & 0x1u);

    /* HSE CSS NMI -> hardware SAFE_OFF (PD3=LOW, PD2=HIGH) & clear HSECSSF */
    volatile uint32_t cifr = 0u;
    volatile uint32_t cicr = 0u;
    volatile uint32_t bsrr = 0u;
    bsp_clock_css_reset_latch_for_test();
    TEST_ASSERT_FALSE(bsp_clock_css_fault_latched());
    TEST_ASSERT_FALSE(bsp_clock_css_nmi_handler_regs(NULL, &cicr, &bsrr));
    TEST_ASSERT_FALSE(bsp_clock_css_nmi_handler_regs(&cifr, NULL, &bsrr));
    TEST_ASSERT_FALSE(bsp_clock_css_nmi_handler_regs(&cifr, &cicr, NULL));
    TEST_ASSERT_FALSE(bsp_clock_css_nmi_handler_regs(&cifr, &cicr, &bsrr)); /* flag not set */

    cifr = BSP_RCC_CIFR_HSECSSF_Msk;
    TEST_ASSERT_TRUE(bsp_clock_css_nmi_handler_regs(&cifr, &cicr, &bsrr));
    TEST_ASSERT_EQUAL_HEX32(BSP_PIN_LV_EN_BSRR_RST | BSP_PIN_CAN_STB_BSRR_SET, bsrr);
    TEST_ASSERT_EQUAL_HEX32(BSP_RCC_CICR_HSECSSC_Msk, cicr);
    TEST_ASSERT_TRUE(bsp_clock_css_fault_latched());

    /* ITCM at 0x00000000 must be rejected (no_itcm == false) */
    size_t n = 0u;
    const bsp_mpu_region_t *st = bsp_mpu_get_static_table(&n);
    bsp_mpu_region_t bad_itcm[BSP_MPU_STATIC_REGION_COUNT + 1u];
    memcpy(bad_itcm, st, n * sizeof(bsp_mpu_region_t));
    bad_itcm[n] = (bsp_mpu_region_t){ 10u, 0x00000000u, BSP_MPU_SIZE_64KB, BSP_MPU_AP_PRIV_RW, 0u, 1u, 0u, 0u, 1u, 0x00u };
    TEST_ASSERT_FALSE(bsp_mpu_validate_table(bad_itcm, n + 1u));

    /* PLL1ON already set before init must be rejected */
    bsp_pwr_regs_t pwr; bsp_flash_regs_t fl; bsp_rcc_regs_t rcc;
    memset(&pwr, 0, sizeof(pwr)); memset(&fl, 0, sizeof(fl)); memset(&rcc, 0, sizeof(rcc));
    pwr.CSR1 = BSP_PWR_CSR1_ACTVOSRDY_Msk; pwr.D3CR = BSP_PWR_D3CR_VOSRDY_Msk;
    rcc.CR = BSP_RCC_CR_HSERDY_Msk | BSP_RCC_CR_HSI48RDY_Msk | BSP_RCC_CR_PLL1ON_Msk;
    TEST_ASSERT_FALSE(bsp_clock_init_regs(&pwr, &fl, &rcc, bsp_clock_get_kdi1_cfg()));
}


extern void bsp_clock_test_set_ready_after(uint32_t polls);

static void test_clock_poll_bound_limit_minus_1_and_timeout(void)
{
    const bsp_clock_cfg_t *cfg = bsp_clock_get_kdi1_cfg();
    bsp_rcc_regs_t   rcc;
    bsp_pwr_regs_t   pwr;
    bsp_flash_regs_t fl;
    memset(&rcc, 0, sizeof(rcc));
    memset(&pwr, 0, sizeof(pwr));
    memset(&fl,  0, sizeof(fl));

    /* (1) Ready at BSP_CLK_POLL_TIMEOUT - 1u -> succeeds (kills i < 1u and i < LIMIT - 1u) */
    bsp_clock_test_set_ready_after(BSP_CLK_POLL_TIMEOUT - 1u);
    TEST_ASSERT_TRUE(bsp_clock_init_regs(&pwr, &fl, &rcc, cfg));

    /* (2) Ready at BSP_CLK_POLL_TIMEOUT -> times out (kills i <= LIMIT and i < LIMIT + 1u) */
    memset(&rcc, 0, sizeof(rcc));
    memset(&pwr, 0, sizeof(pwr));
    memset(&fl,  0, sizeof(fl));
    bsp_clock_test_set_ready_after(BSP_CLK_POLL_TIMEOUT);
    TEST_ASSERT_FALSE(bsp_clock_init_regs(&pwr, &fl, &rcc, cfg));

    /* (3) Reset hook and confirm never-arrives (all ready bits 0) -> times out returning false */
    bsp_clock_test_set_ready_after(0u);
    memset(&rcc, 0, sizeof(rcc));
    memset(&pwr, 0, sizeof(pwr));
    memset(&fl,  0, sizeof(fl));
    TEST_ASSERT_FALSE(bsp_clock_init_regs(&pwr, &fl, &rcc, cfg));
}

/* --- WP2-L6-01 (Lead ask-nb5plu): GPIO_SM_0 read-back helper used by SVC 0xCA (bsp_pins.c is a Phase 1 coverage TU) --- */
extern void bsp_pins_test_bind_lv_verify_gpiod(const bsp_gpio_regs_t *gpiod);

static void lv_sm0_good(bsp_gpio_regs_t *g, bool on)
{
    (void)memset(g, 0, sizeof(*g));
    g->MODER = 0x00000040u;
    g->ODR   = on ? 0x00000008u : 0u;
}

static void test_pins_lv_output_verify_gpio_sm0(void)
{
    bsp_gpio_regs_t g;
    bsp_gpio_regs_t mock;

    bsp_pins_test_bind_lv_verify_gpiod(NULL);

    lv_sm0_good(&g, false);
    TEST_ASSERT_TRUE(bsp_pins_lv_output_verify_regs(&g, false));
    TEST_ASSERT_FALSE(bsp_pins_lv_output_verify_regs(&g, true));
    lv_sm0_good(&g, true);
    TEST_ASSERT_TRUE(bsp_pins_lv_output_verify_regs(&g, true));
    TEST_ASSERT_FALSE(bsp_pins_lv_output_verify_regs(&g, false));

    lv_sm0_good(&g, false);
    g.MODER = 0x00000000u;
    TEST_ASSERT_FALSE(bsp_pins_lv_output_verify_regs(&g, false));
    g.MODER = 0x000000C0u;
    TEST_ASSERT_FALSE(bsp_pins_lv_output_verify_regs(&g, false));
    lv_sm0_good(&g, false);
    g.OTYPER = 0x00000008u;
    TEST_ASSERT_FALSE(bsp_pins_lv_output_verify_regs(&g, false));
    lv_sm0_good(&g, false);
    g.PUPDR = 0x00000080u;
    TEST_ASSERT_FALSE(bsp_pins_lv_output_verify_regs(&g, false));

    TEST_ASSERT_FALSE(bsp_pins_lv_output_verify_regs(NULL, false));

    /* Host mock hook overrides the passed register image */
    lv_sm0_good(&g, false);
    lv_sm0_good(&mock, true);
    bsp_pins_test_bind_lv_verify_gpiod(&mock);
    TEST_ASSERT_FALSE(bsp_pins_lv_output_verify_regs(&g, false));
    TEST_ASSERT_TRUE(bsp_pins_lv_output_verify_regs(&g, true));
    TEST_ASSERT_TRUE(bsp_pins_lv_output_verify_regs(NULL, true));
    bsp_pins_test_bind_lv_verify_gpiod(NULL);
    TEST_ASSERT_TRUE(bsp_pins_lv_output_verify_regs(&g, false));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_mpu_static_table_valid_and_invariants);
    RUN_TEST(test_mpu_encode_and_negative_validation);
    RUN_TEST(test_mpu_table_negative_and_init_regs);
    RUN_TEST(test_clock_kdi1_nominal_400mhz_and_pll2q_80mhz);
    RUN_TEST(test_clock_validation_boundaries_and_rejections);
    RUN_TEST(test_clock_init_regs_and_timeouts);
    RUN_TEST(test_pins_safe_state_and_ed11_lckr_sequence);
    RUN_TEST(test_pins_negative_and_lckr_failure);
    RUN_TEST(test_flash_config_block_layout_v1_3);
    RUN_TEST(test_mpu_seal_r9_and_hse_css_nmi);
    RUN_TEST(test_clock_poll_bound_limit_minus_1_and_timeout);
    RUN_TEST(test_pins_lv_output_verify_gpio_sm0);
    return UNITY_END();
}
