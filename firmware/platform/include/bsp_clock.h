#ifndef KDI1_BSP_CLOCK_H
#define KDI1_BSP_CLOCK_H

#include <stdbool.h>
#include <stdint.h>

/*
 * KDI-1 WP1 Platform Clock Tree — STM32H723VGT6 (400 MHz VOS1, PLL2Q 80 MHz)
 *
 * Citations:
 *   - pinmap.md Section 3.1: Y1 = 25 MHz HSE crystal (DS13313 Table 33: 4-50 MHz).
 *   - DS13313 Table 12 (p.90-91): VOS1 max limits: fCPU <= 400 MHz, fAXI/fHCLK <= 200 MHz,
 *     fPCLK1/2/3/4 <= 100 MHz.
 *   - DS13313 Table 39 (PLL1) & Table 41 (PLL2/3), wide VCO:
 *     fPLL_IN 2-16 MHz, fVCO_OUT 192-836 MHz, fPLL_OUT <= 400 MHz at VOS1.
 *   - RM0468 Rev 3 Table 16 (FLASH): at VOS1 & fAXI in ]133, 200] MHz:
 *     LATENCY = 2 WS (0x2), WRHIGHFREQ = 0b10 (0x2).
 *   - RM0468 Rev 3 Section 6.8.6: PWR_D3CR VOS[1:0] = 0b11 (VOS1), VOSRDY bit 13.
 *   - RM0468 Rev 3 Section 8.7: RCC register offsets & bit fields; FDCANSEL[1:0] = 0b10 (PLL2Q).
 *   - Architecture v1.5 Section 2: 400 MHz VOS1 (keeps TCM ECC enabled), PLL2Q = 80 MHz FDCAN,
 *     HSI48 for USB 48 MHz.
 */

/* Peripheral base addresses (RM0468 Rev 3 Table 7, p.134-137) */
#define BSP_FLASH_BASE_ADDR       (0x52002000u)
#define BSP_RCC_BASE_ADDR         (0x58024400u)
#define BSP_PWR_BASE_ADDR         (0x58024800u)

/* Clock frequency limits at VOS1 (DS13313 Tables 12, 33, 39, 41) */
#define BSP_CLK_HSE_MIN_HZ        (4000000u)
#define BSP_CLK_HSE_MAX_HZ        (50000000u)
#define BSP_CLK_PLL_IN_MIN_HZ     (2000000u)
#define BSP_CLK_PLL_IN_MAX_HZ     (16000000u)
#define BSP_CLK_VCO_WIDE_MIN_HZ   (192000000u)
#define BSP_CLK_VCO_WIDE_MAX_HZ   (836000000u)
#define BSP_CLK_VOS1_AXI_MAX_HZ   (200000000u)
#define BSP_CLK_VOS1_PCLK_MAX_HZ  (100000000u)
#define BSP_CLK_VOS1_PLL_MAX_HZ   (400000000u)

/* Nominal KDI-1 HSE frequency (pinmap.md Section 3.1) */
#define BSP_CLK_KDI1_HSE_HZ       (25000000u)

/* Bounded hardware ready-poll loop limit (UNVERIFIED on real silicon; prevents infinite hang) */
#define BSP_CLK_POLL_TIMEOUT      (100000u)

/* PWR register bit masks (RM0468 Rev 3 Sections 6.8.2, 6.8.4, 6.8.6) */
#define BSP_PWR_CR3_LDOEN_Msk      (0x00000002u) /* Bit 1 */
#define BSP_PWR_CSR1_ACTVOSRDY_Msk (0x00002000u) /* Bit 13 */
#define BSP_PWR_D3CR_VOSRDY_Msk    (0x00002000u) /* Bit 13 */
#define BSP_PWR_D3CR_VOS_Msk       (0x0000C000u) /* Bits 15:14 */
#define BSP_PWR_D3CR_VOS1_Val      (0x0000C000u) /* 0b11 = Scale 1 */

/* FLASH_ACR register bit masks (RM0468 Rev 3 Table 16 & Section 4.9.1) */
#define BSP_FLASH_ACR_LATENCY_Pos    (0u)
#define BSP_FLASH_ACR_LATENCY_Msk    (0x0000000Fu)
#define BSP_FLASH_ACR_WRHIGHFREQ_Pos (4u)
#define BSP_FLASH_ACR_WRHIGHFREQ_Msk (0x00000030u)

/* RCC_CR bit masks (RM0468 Rev 3 Section 8.7.2) */
#define BSP_RCC_CR_HSI48ON_Msk    (0x00001000u) /* Bit 12 */
#define BSP_RCC_CR_HSI48RDY_Msk   (0x00002000u) /* Bit 13 */
#define BSP_RCC_CR_HSEON_Msk      (0x00010000u) /* Bit 16 */
#define BSP_RCC_CR_HSERDY_Msk     (0x00020000u) /* Bit 17 */
#define BSP_RCC_CR_HSECSSON_Msk   (0x00080000u) /* Bit 19: RM0468 Rev 3 Sec 8.7.2 p.364 (set-only) */
#define BSP_RCC_CIFR_HSECSSF_Msk  (0x00000400u) /* Bit 10: RM0468 Rev 3 Sec 8.7.23 p.402 */
#define BSP_RCC_CICR_HSECSSC_Msk  (0x00000400u) /* Bit 10: RM0468 Rev 3 Sec 8.7.24 p.404 */
#define BSP_RCC_CR_HSEBYP_Msk     (0x00040000u) /* Bit 18 */
#define BSP_RCC_CR_PLL1ON_Msk     (0x01000000u) /* Bit 24 */
#define BSP_RCC_CR_PLL1RDY_Msk    (0x02000000u) /* Bit 25 */
#define BSP_RCC_CR_PLL2ON_Msk     (0x04000000u) /* Bit 26 */
#define BSP_RCC_CR_PLL2RDY_Msk    (0x08000000u) /* Bit 27 */

/* RCC_CFGR bit masks (RM0468 Rev 3 Section 8.7.6) */
#define BSP_RCC_CFGR_SW_Msk       (0x00000007u) /* Bits 2:0 */
#define BSP_RCC_CFGR_SW_PLL1      (0x00000003u) /* 011: PLL1 selected as SYSCLK */
#define BSP_RCC_CFGR_SWS_Msk      (0x00000038u) /* Bits 5:3 */
#define BSP_RCC_CFGR_SWS_PLL1     (0x00000018u) /* 011: PLL1 used as SYSCLK */

/* RCC_PLLCKSELR bit positions (RM0468 Rev 3 Section 8.7.10) */
#define BSP_RCC_PLLCKSELR_PLLSRC_HSE (0x00000002u) /* 10: HSE */
#define BSP_RCC_PLLCKSELR_DIVM1_Pos  (4u)
#define BSP_RCC_PLLCKSELR_DIVM2_Pos  (12u)

/* RCC_PLLCFGR bit positions (RM0468 Rev 3 Section 8.7.11) */
#define BSP_RCC_PLLCFGR_PLL1RGE_Pos  (2u)
#define BSP_RCC_PLLCFGR_PLL2RGE_Pos  (6u)
#define BSP_RCC_PLLCFGR_DIVP1EN_Msk  (0x00010000u) /* Bit 16 */
#define BSP_RCC_PLLCFGR_DIVQ2EN_Msk  (0x00100000u) /* Bit 20 */

/* RCC_D2CCIP1R bit masks (RM0468 Rev 3 Section 8.7.19) */
#define BSP_RCC_D2CCIP1R_FDCANSEL_Msk   (0x30000000u) /* Bits 29:28 */
#define BSP_RCC_D2CCIP1R_FDCANSEL_PLL2Q (0x20000000u) /* 10: pll2_q_ck */

typedef struct {
    volatile uint32_t CR1;  /* 0x000 */
    volatile uint32_t CSR1; /* 0x004 */
    volatile uint32_t CR2;  /* 0x008 */
    volatile uint32_t CR3;  /* 0x00C */
    volatile uint32_t CPUCR;/* 0x010 */
    volatile uint32_t RSVD; /* 0x014 */
    volatile uint32_t D3CR; /* 0x018 */
} bsp_pwr_regs_t;

typedef struct {
    volatile uint32_t ACR;  /* 0x000 */
} bsp_flash_regs_t;

typedef struct {
    volatile uint32_t CR;         /* 0x000 */
    volatile uint32_t HSICFGR;    /* 0x004 (RM0468 Rev 3 Section 8.7.3) */
    volatile uint32_t CRRCR;      /* 0x008 */
    volatile uint32_t CSICFGR;    /* 0x00C (RM0468 Rev 3 Section 8.7.5) */
    volatile uint32_t CFGR;       /* 0x010 */
    volatile uint32_t RSVD1;      /* 0x014 */
    volatile uint32_t D1CFGR;     /* 0x018 */
    volatile uint32_t D2CFGR;     /* 0x01C */
    volatile uint32_t D3CFGR;     /* 0x020 */
    volatile uint32_t RSVD2;      /* 0x024 */
    volatile uint32_t PLLCKSELR;  /* 0x028 */
    volatile uint32_t PLLCFGR;    /* 0x02C */
    volatile uint32_t PLL1DIVR;   /* 0x030 */
    volatile uint32_t PLL1FRACR;  /* 0x034 */
    volatile uint32_t PLL2DIVR;   /* 0x038 */
    volatile uint32_t PLL2FRACR;  /* 0x03C */
    volatile uint32_t PLL3DIVR;   /* 0x040 */
    volatile uint32_t PLL3FRACR;  /* 0x044 */
    volatile uint32_t RSVD3;      /* 0x048 */
    volatile uint32_t D1CCIPR;    /* 0x04C */
    volatile uint32_t D2CCIP1R;   /* 0x050 */
} bsp_rcc_regs_t;

typedef struct {
    uint32_t hse_hz;
    uint32_t divm1;
    uint32_t divn1;
    uint32_t divp1;
    uint32_t divq1;
    uint32_t divr1;
    uint32_t divm2;
    uint32_t divn2;
    uint32_t divp2;
    uint32_t divq2;
    uint32_t divr2;
    uint32_t d1cpre_div;
    uint32_t hpre_div;
    uint32_t d1ppre_div;
    uint32_t d2ppre1_div;
    uint32_t d2ppre2_div;
    uint32_t d3ppre_div;
    uint32_t flash_latency;
    uint32_t flash_wrhighfreq;
} bsp_clock_cfg_t;

typedef struct {
    uint32_t pll1_ref_hz;
    uint32_t pll1_vco_hz;
    uint32_t sysclk_hz;
    uint32_t cpu_hz;
    uint32_t axi_hz;
    uint32_t hclk_hz;
    uint32_t pclk1_hz;
    uint32_t pclk2_hz;
    uint32_t pclk3_hz;
    uint32_t pclk4_hz;
    uint32_t pll2_ref_hz;
    uint32_t pll2_vco_hz;
    uint32_t pll2_q_hz;
} bsp_clock_freqs_t;

const bsp_clock_cfg_t *bsp_clock_get_kdi1_cfg(void);
bool bsp_clock_compute_and_validate(const bsp_clock_cfg_t *cfg, bsp_clock_freqs_t *out);
bool bsp_clock_init_regs(bsp_pwr_regs_t *pwr,
                         bsp_flash_regs_t *flash,
                         bsp_rcc_regs_t *rcc,
                         const bsp_clock_cfg_t *cfg);

bool bsp_clock_css_nmi_handler_regs(const volatile uint32_t *rcc_cifr,
                                    volatile uint32_t *rcc_cicr,
                                    volatile uint32_t *gpiod_bsrr);
bool bsp_clock_css_fault_latched(void);
#if defined(KDI1_TEST_HOOKS) || defined(KDI1_PLATFORM_TEST_HOOKS)
#if defined(BUILD_PROFILE_RELEASE) && (BUILD_PROFILE_RELEASE != 0)
#error "WP1-P2-06: KDI1_TEST_HOOKS must not be defined in RELEASE builds"
#endif
void bsp_clock_css_reset_latch_for_test(void);
#endif

#if defined(PLATFORM_TARGET_STM32H7)
bool bsp_clock_init(void);
#endif


#if (defined(KDI1_TEST_HOOKS) || defined(KDI1_PLATFORM_TEST_HOOKS)) && defined(BUILD_PROFILE_RELEASE)
#error "WP1-P2-06: Test hook defines (KDI1_TEST_HOOKS / KDI1_PLATFORM_TEST_HOOKS) are forbidden in RELEASE builds"
#endif

#endif /* KDI1_BSP_CLOCK_H */
