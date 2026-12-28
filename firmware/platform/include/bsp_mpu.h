#ifndef KDI1_BSP_MPU_H
#define KDI1_BSP_MPU_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/*
 * KDI-1 WP1 Platform MPU Configuration — STM32H723VGT6 (Cortex-M7, FreeRTOS-MPU V11.3.3)
 *
 * Citations:
 *   - Lead ruling L-26 (R3, R4, R5) & vendored third_party/freertos/:
 *       * portmacro.h:183-191: R0..R10 per-task (11), R11 stack, R12 general peripherals (disabled per R4),
 *         R13 unpriv flash (0x08000000, 512 KB, excludes Sector 7 FLASH_CFG), R14 priv flash (32 KB),
 *         R15 priv RAM (0x20000000, 16 KB: .msp_stack + .privileged_data + .kdi1_supervision_priv).
 *       * port.c:1156-1163 (context switch rewrites R0..R11), port.c:1285-1331 (prvSetupMPU + PRIVDEFENA).
 *   - PM0253 Section 4.6 (p.222-229): Tables 84, 86, 88, 89, 91, 93.
 *   - RM0468 Rev 3 Section 2.4 Table 7 (p.137-138).
 */

#define BSP_MPU_TOTAL_REGIONS        (16u)
#define BSP_MPU_STATIC_REGION_COUNT  (3u)
#define BSP_MPU_REGION_PERIPH_R12    (12u)
#define BSP_MPU_REGION_UNPRIV_FLASH  (13u)
#define BSP_MPU_REGION_PRIV_FLASH    (14u)
#define BSP_MPU_REGION_PRIV_RAM      (15u)
#define BSP_MPU_MIN_SIZE_ENC         (4u)
#define BSP_MPU_MAX_SIZE_ENC         (31u)

#define BSP_MPU_BASE_ADDR            (0xE000ED90u)
#define BSP_MPU_CTRL_ENABLE_Msk      (1u << 0u)
#define BSP_MPU_CTRL_HFNMIENA_Msk    (1u << 1u)
#define BSP_MPU_CTRL_PRIVDEFENA_Msk  (1u << 2u)
#define BSP_MPU_RBAR_VALID_Msk       (1u << 4u)
#define BSP_MPU_RBAR_REGION_Msk      (0x0Fu)
#define BSP_MPU_RASR_ENABLE_Pos      (0u)
#define BSP_MPU_RASR_SIZE_Pos        (1u)
#define BSP_MPU_RASR_SRD_Pos         (8u)
#define BSP_MPU_RASR_B_Pos           (16u)
#define BSP_MPU_RASR_C_Pos           (17u)
#define BSP_MPU_RASR_S_Pos           (18u)
#define BSP_MPU_RASR_TEX_Pos         (19u)
#define BSP_MPU_RASR_AP_Pos          (24u)
#define BSP_MPU_RASR_XN_Pos          (28u)

#define BSP_MPU_AP_NO_ACCESS         (0u)
#define BSP_MPU_AP_PRIV_RW           (1u)
#define BSP_MPU_AP_PRIV_RW_UNPRIV_RO (2u)
#define BSP_MPU_AP_FULL_ACCESS       (3u)
#define BSP_MPU_AP_PRIV_RO           (5u)
#define BSP_MPU_AP_RO_ALL            (6u)

#define BSP_MPU_SIZE_64B             (5u)
#define BSP_MPU_SIZE_512B            (8u)
#define BSP_MPU_SIZE_1KB             (9u)
#define BSP_MPU_SIZE_2KB             (10u)
#define BSP_MPU_SIZE_4KB             (11u)
#define BSP_MPU_SIZE_8KB             (12u)
#define BSP_MPU_SIZE_16KB            (13u)
#define BSP_MPU_SIZE_32KB            (14u)
#define BSP_MPU_SIZE_64KB            (15u)
#define BSP_MPU_SIZE_128KB           (16u)
#define BSP_MPU_SIZE_512KB           (18u)
#define BSP_MPU_SIZE_1MB             (19u)
#define BSP_MPU_SIZE_512MB           (28u)
#define BSP_MPU_SIZE_4GB             (31u)

typedef struct {
    volatile uint32_t TYPE;
    volatile uint32_t CTRL;
    volatile uint32_t RNR;
    volatile uint32_t RBAR;
    volatile uint32_t RASR;
} bsp_mpu_regs_t;

typedef struct {
    uint8_t  region_num;
    uint32_t base_addr;
    uint8_t  size_enc;
    uint8_t  ap;
    uint8_t  xn;
    uint8_t  tex;
    uint8_t  c;
    uint8_t  b;
    uint8_t  s;
    uint8_t  srd;
} bsp_mpu_region_t;

typedef struct {
    uint32_t rbar;
    uint32_t rasr;
} bsp_mpu_encoded_t;

const bsp_mpu_region_t *bsp_mpu_get_static_table(size_t *count);
bool bsp_mpu_encode_region(const bsp_mpu_region_t *region, bsp_mpu_encoded_t *out);
bool bsp_mpu_validate_region(const bsp_mpu_region_t *region);
bool bsp_mpu_validate_table(const bsp_mpu_region_t *table, size_t count);
bool bsp_mpu_init_regs(bsp_mpu_regs_t *mpu, const bsp_mpu_region_t *table, size_t count);
bool bsp_mpu_seal_supervision_priv_regs(bsp_mpu_regs_t *mpu);
bool bsp_mpu_is_supervision_priv_sealed(void);

#if defined(PLATFORM_TARGET_STM32H7)
bool bsp_mpu_init(void);
#endif

#if (defined(KDI1_TEST_HOOKS) || defined(KDI1_PLATFORM_TEST_HOOKS)) && defined(BUILD_PROFILE_RELEASE)
#error "WP1-P2-06: Test hook defines (KDI1_TEST_HOOKS / KDI1_PLATFORM_TEST_HOOKS) are forbidden in RELEASE builds"
#endif

#endif /* KDI1_BSP_MPU_H */
