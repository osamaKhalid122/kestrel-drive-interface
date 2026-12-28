#include "bsp_mpu.h"
#include "bsp_config.h"
#include "bsp_freertos_defs.h"

_Static_assert(BSP_MPU_TOTAL_REGIONS == (uint32_t)configTOTAL_MPU_REGIONS,
               "BSP_MPU_TOTAL_REGIONS must match configTOTAL_MPU_REGIONS");
_Static_assert(BSP_MPU_REGION_PERIPH_R12 == (uint32_t)portGENERAL_PERIPHERALS_REGION,
               "BSP_MPU_REGION_PERIPH_R12 must match portGENERAL_PERIPHERALS_REGION");
_Static_assert(BSP_MPU_REGION_UNPRIV_FLASH == (uint32_t)portUNPRIVILEGED_FLASH_REGION,
               "BSP_MPU_REGION_UNPRIV_FLASH must match portUNPRIVILEGED_FLASH_REGION");
_Static_assert(BSP_MPU_REGION_PRIV_FLASH == (uint32_t)portPRIVILEGED_FLASH_REGION,
               "BSP_MPU_REGION_PRIV_FLASH must match portPRIVILEGED_FLASH_REGION");
_Static_assert(BSP_MPU_REGION_PRIV_RAM == (uint32_t)portPRIVILEGED_RAM_REGION,
               "BSP_MPU_REGION_PRIV_RAM must match portPRIVILEGED_RAM_REGION");

static bool s_supervision_priv_sealed = false;

#if defined(PLATFORM_TARGET_STM32H7)
#define KDI1_MPU_DSB() __asm volatile ("dsb" ::: "memory")
#define KDI1_MPU_ISB() __asm volatile ("isb" ::: "memory")
#else
#if defined(KDI1_PLATFORM_TEST_HOOKS)
static uint32_t s_mpu_barrier_log[4];
static uint32_t s_mpu_barrier_count = 0u;
static uint32_t s_mpu_cleared_mask  = 0u;

void bsp_mpu_test_reset_trace(void);
uint32_t bsp_mpu_test_get_barrier_count(void);
uint32_t bsp_mpu_test_get_barrier_event(uint32_t idx);
uint32_t bsp_mpu_test_get_cleared_mask(void);

void bsp_mpu_test_reset_trace(void)
{
    s_mpu_barrier_count = 0u;
    s_mpu_cleared_mask  = 0u;
    s_mpu_barrier_log[0] = 0u;
    s_mpu_barrier_log[1] = 0u;
    s_mpu_barrier_log[2] = 0u;
    s_mpu_barrier_log[3] = 0u;
    s_supervision_priv_sealed = false;
}

uint32_t bsp_mpu_test_get_barrier_count(void)
{
    return s_mpu_barrier_count;
}

uint32_t bsp_mpu_test_get_barrier_event(uint32_t idx)
{
    return (idx < 4u) ? s_mpu_barrier_log[idx] : 0u;
}

uint32_t bsp_mpu_test_get_cleared_mask(void)
{
    return s_mpu_cleared_mask;
}

static void record_barrier(uint32_t tag)
{
    if (s_mpu_barrier_count < 4u) {
        s_mpu_barrier_log[s_mpu_barrier_count] = tag;
        s_mpu_barrier_count++;
    }
}
#define KDI1_MPU_DSB() record_barrier(1u)
#define KDI1_MPU_ISB() record_barrier(2u)
#else
#define KDI1_MPU_DSB() do { } while (0)
#define KDI1_MPU_ISB() do { } while (0)
#endif
#endif

static bool is_valid_ap(uint8_t ap)
{
    return (ap == BSP_MPU_AP_NO_ACCESS) ||
           (ap == BSP_MPU_AP_PRIV_RW) ||
           (ap == BSP_MPU_AP_PRIV_RW_UNPRIV_RO) ||
           (ap == BSP_MPU_AP_FULL_ACCESS) ||
           (ap == BSP_MPU_AP_PRIV_RO) ||
           (ap == BSP_MPU_AP_RO_ALL);
}

static bool is_valid_tex_c_b(uint8_t tex, uint8_t c, uint8_t b)
{
    bool ok = false;

    if (tex == 0u) {
        ok = (c <= 1u) && (b <= 1u);
    } else if (tex == 1u) {
        ok = ((c == 0u) && (b == 0u)) || ((c == 1u) && (b == 1u));
    } else if (tex == 2u) {
        ok = (c == 0u) && (b == 0u);
    } else {
        ok = false;
    }
    return ok;
}

static bool is_base_aligned(uint32_t base_addr, uint8_t size_enc)
{
    bool aligned = false;

    if (size_enc == BSP_MPU_MAX_SIZE_ENC) {
        aligned = (base_addr == 0u);
    } else {
        uint32_t region_size = ((uint32_t)1u << ((uint32_t)size_enc + 1u));
        aligned = ((base_addr & (region_size - 1u)) == 0u);
    }
    return aligned;
}

static bool is_noncache_shareable_xn(const bsp_mpu_region_t *r)
{
    return (r->tex == 1u) && (r->c == 0u) && (r->s == 1u) && (r->xn == 1u);
}

KDI1_PRIV_FUNC const bsp_mpu_region_t *bsp_mpu_get_static_table(size_t *count)
{
    static const bsp_mpu_region_t s_static_mpu_table[BSP_MPU_STATIC_REGION_COUNT] = {
        { BSP_MPU_REGION_UNPRIV_FLASH, 0x08000000u, BSP_MPU_SIZE_512KB, BSP_MPU_AP_RO_ALL,  0u, 0u, 1u, 0u, 0u, 0x00u },
        { BSP_MPU_REGION_PRIV_FLASH,   0x08000000u, BSP_MPU_SIZE_32KB,  BSP_MPU_AP_PRIV_RO, 0u, 0u, 1u, 0u, 0u, 0x00u },
        { BSP_MPU_REGION_PRIV_RAM,     0x20000000u, BSP_MPU_SIZE_16KB,  BSP_MPU_AP_PRIV_RW, 1u, 1u, 0u, 0u, 1u, 0x00u }
    };

    if (count != NULL) {
        *count = BSP_MPU_STATIC_REGION_COUNT;
    }
    return s_static_mpu_table;
}

KDI1_PRIV_FUNC bool bsp_mpu_validate_region(const bsp_mpu_region_t *region)
{
    bool ok = false;

    if (region != NULL) {
        bool num_ok  = (region->region_num < BSP_MPU_TOTAL_REGIONS);
        bool size_ok = (region->size_enc >= BSP_MPU_MIN_SIZE_ENC) &&
                       (region->size_enc <= BSP_MPU_MAX_SIZE_ENC);
        bool ap_ok   = is_valid_ap(region->ap);
        bool attr_ok = (region->xn <= 1u) && (region->s <= 1u) &&
                       is_valid_tex_c_b(region->tex, region->c, region->b);
        bool srd_ok  = (region->size_enc >= 7u) || (region->srd == 0u);

        if (num_ok && size_ok && ap_ok && attr_ok && srd_ok) {
            ok = is_base_aligned(region->base_addr, region->size_enc);
        }
    }
    return ok;
}

KDI1_PRIV_FUNC bool bsp_mpu_encode_region(const bsp_mpu_region_t *region, bsp_mpu_encoded_t *out)
{
    bool ok = false;

    if ((out != NULL) && bsp_mpu_validate_region(region)) {
        uint32_t rbar = (region->base_addr & 0xFFFFFFE0u) |
                        BSP_MPU_RBAR_VALID_Msk |
                        ((uint32_t)region->region_num & BSP_MPU_RBAR_REGION_Msk);

        uint32_t rasr = (((uint32_t)region->xn) << BSP_MPU_RASR_XN_Pos) |
                        (((uint32_t)region->ap) << BSP_MPU_RASR_AP_Pos) |
                        (((uint32_t)region->tex) << BSP_MPU_RASR_TEX_Pos) |
                        (((uint32_t)region->s) << BSP_MPU_RASR_S_Pos) |
                        (((uint32_t)region->c) << BSP_MPU_RASR_C_Pos) |
                        (((uint32_t)region->b) << BSP_MPU_RASR_B_Pos) |
                        (((uint32_t)region->srd) << BSP_MPU_RASR_SRD_Pos) |
                        (((uint32_t)region->size_enc) << BSP_MPU_RASR_SIZE_Pos) |
                        ((uint32_t)1u << BSP_MPU_RASR_ENABLE_Pos);

        out->rbar = rbar;
        out->rasr = rasr;
        ok = true;
    }
    return ok;
}

KDI1_PRIV_FUNC bool bsp_mpu_validate_table(const bsp_mpu_region_t *table, size_t count)
{
    bool ok = false;

    if ((table != NULL) && (count == BSP_MPU_STATIC_REGION_COUNT)) {
        uint32_t used_mask = 0u;
        bool all_valid = true;
        bool r13_ok    = false;
        bool r14_ok    = false;
        bool r15_ok    = false;

        for (size_t i = 0u; i < count; i++) {
            const bsp_mpu_region_t *r = &table[i];
            if (!bsp_mpu_validate_region(r) || (r->region_num < BSP_MPU_REGION_UNPRIV_FLASH)) {
                all_valid = false;
            } else {
                uint32_t bit = ((uint32_t)1u << r->region_num);
                if ((used_mask & bit) != 0u) {
                    all_valid = false;
                } else {
                    used_mask |= bit;
                    if ((r->region_num == BSP_MPU_REGION_UNPRIV_FLASH) &&
                        (r->base_addr == 0x08000000u) && (r->size_enc == BSP_MPU_SIZE_512KB)) {
                        r13_ok = (r->ap == BSP_MPU_AP_RO_ALL) && (r->xn == 0u) && (r->srd == 0u);
                    }
                    if ((r->region_num == BSP_MPU_REGION_PRIV_FLASH) &&
                        (r->base_addr == 0x08000000u) && (r->size_enc == BSP_MPU_SIZE_32KB)) {
                        r14_ok = (r->ap == BSP_MPU_AP_PRIV_RO) && (r->xn == 0u) && (r->srd == 0u);
                    }
                    if ((r->region_num == BSP_MPU_REGION_PRIV_RAM) &&
                        (r->base_addr == 0x20000000u) && (r->size_enc == BSP_MPU_SIZE_16KB)) {
                        r15_ok = (r->ap == BSP_MPU_AP_PRIV_RW) && is_noncache_shareable_xn(r) && (r->srd == 0u);
                    }
                }
            }
        }
        ok = all_valid && r13_ok && r14_ok && r15_ok;
    }
    return ok;
}

KDI1_PRIV_FUNC bool bsp_mpu_init_regs(bsp_mpu_regs_t *mpu,
                                      const bsp_mpu_region_t *table,
                                      size_t count)
{
    bool ok = false;

    if ((mpu != NULL) && bsp_mpu_validate_table(table, count)) {
        KDI1_MPU_DSB();
        mpu->CTRL = 0u;

        for (uint32_t r = 0u; r < BSP_MPU_TOTAL_REGIONS; r++) {
            mpu->RNR  = r;
            mpu->RASR = 0u;
#if defined(KDI1_PLATFORM_TEST_HOOKS)
            s_mpu_cleared_mask |= ((uint32_t)1u << r);
#endif
        }

        for (size_t i = 0u; i < count; i++) {
            bsp_mpu_encoded_t enc = { 0u, 0u };
            (void)bsp_mpu_encode_region(&table[i], &enc);
            mpu->RNR  = (uint32_t)table[i].region_num;
            mpu->RBAR = enc.rbar;
            mpu->RASR = enc.rasr;
        }

        mpu->CTRL = BSP_MPU_CTRL_ENABLE_Msk | BSP_MPU_CTRL_PRIVDEFENA_Msk;
        KDI1_MPU_DSB();
        KDI1_MPU_ISB();
        ok = ((mpu->CTRL & (BSP_MPU_CTRL_ENABLE_Msk | BSP_MPU_CTRL_PRIVDEFENA_Msk)) ==
              (BSP_MPU_CTRL_ENABLE_Msk | BSP_MPU_CTRL_PRIVDEFENA_Msk));
    }
    return ok;
}

#if defined(PLATFORM_TARGET_STM32H7)
KDI1_PRIV_FUNC bool bsp_mpu_init(void)
{
    bsp_mpu_regs_t *mpu = (bsp_mpu_regs_t *)BSP_MPU_BASE_ADDR;
    size_t count = 0u;
    const bsp_mpu_region_t *table = bsp_mpu_get_static_table(&count);
    return bsp_mpu_init_regs(mpu, table, count);
}
#endif

KDI1_PRIV_FUNC bool bsp_mpu_seal_supervision_priv_regs(bsp_mpu_regs_t *mpu)
{
    bool ok = false;

    if (mpu != NULL) {
        static const bsp_mpu_region_t priv_ram_r15 = {
            BSP_MPU_REGION_PRIV_RAM, 0x20000000u, BSP_MPU_SIZE_16KB,
            BSP_MPU_AP_PRIV_RW, 1u, 1u, 0u, 0u, 1u, 0x00u
        };
        bsp_mpu_encoded_t enc = { 0u, 0u };
        (void)bsp_mpu_encode_region(&priv_ram_r15, &enc);
        KDI1_MPU_DSB();
        mpu->RNR  = (uint32_t)BSP_MPU_REGION_PRIV_RAM;
        mpu->RBAR = enc.rbar;
        mpu->RASR = enc.rasr;
        KDI1_MPU_DSB();
        KDI1_MPU_ISB();
        s_supervision_priv_sealed = true;
        ok = true;
    }
    return ok;
}

KDI1_PRIV_FUNC bool bsp_mpu_is_supervision_priv_sealed(void)
{
    return s_supervision_priv_sealed;
}
