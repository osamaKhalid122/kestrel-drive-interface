#include "bsp_clock.h"
#include "bsp_config.h"
#include "bsp_pins.h"
#include <stddef.h>

static volatile bool s_css_fault_latched = false;

static bool encode_ahb_prescaler(uint32_t div, uint32_t *code)
{
    bool ok = true;

    /* RM0468 Rev 3 Section 8.7.7 (D1CPRE / HPRE): 0=div1, 8=div2, 9=div4, 10=div8, 11=div16 */
    if (div == 1u) {
        *code = 0x0u;
    } else if (div == 2u) {
        *code = 0x8u;
    } else if (div == 4u) {
        *code = 0x9u;
    } else if (div == 8u) {
        *code = 0xAu;
    } else if (div == 16u) {
        *code = 0xBu;
    } else {
        ok = false;
    }
    return ok;
}

static bool encode_apb_prescaler(uint32_t div, uint32_t *code)
{
    bool ok = true;

    /* RM0468 Rev 3 Sections 8.7.7-8.7.9: 0=div1, 4=div2, 5=div4, 6=div8, 7=div16 */
    if (div == 1u) {
        *code = 0x0u;
    } else if (div == 2u) {
        *code = 0x4u;
    } else if (div == 4u) {
        *code = 0x5u;
    } else if (div == 8u) {
        *code = 0x6u;
    } else if (div == 16u) {
        *code = 0x7u;
    } else {
        ok = false;
    }
    return ok;
}

static uint32_t encode_pll_rge(uint32_t ref_hz)
{
    uint32_t rge;

    /* RM0468 Rev 3 Section 8.7.11: 01=2-4 MHz, 10=4-8 MHz, 11=8-16 MHz */
    if (ref_hz < 4000000u) {
        rge = 0x1u;
    } else if (ref_hz < 8000000u) {
        rge = 0x2u;
    } else {
        rge = 0x3u;
    }
    return rge;
}

static bool check_flash_vos1(uint32_t axi_hz, uint32_t latency, uint32_t wrhighfreq)
{
    uint32_t min_ws;

    /* RM0468 Rev 3 Table 16 (VOS1): <=67 MHz -> 0 WS, <=133 MHz -> 1 WS, <=200 MHz -> 2 WS */
    if (axi_hz <= 67000000u) {
        min_ws = 0u;
    } else if (axi_hz <= 133000000u) {
        min_ws = 1u;
    } else {
        min_ws = 2u;
    }
    return (latency >= min_ws) && (latency <= 7u) && (wrhighfreq >= min_ws) && (wrhighfreq <= 3u);
}

#if defined(KDI1_PLATFORM_TEST_HOOKS)
static uint32_t s_clk_ready_after = 0u;
void bsp_clock_test_set_ready_after(uint32_t polls);
void bsp_clock_test_set_ready_after(uint32_t polls)
{
    s_clk_ready_after = polls;
}
#endif

static bool wait_reg_mask(const volatile uint32_t *reg, uint32_t mask, uint32_t expected)
{
    bool ready = false;

    for (uint32_t i = 0u; i < BSP_CLK_POLL_TIMEOUT; i++) {
#if defined(KDI1_PLATFORM_TEST_HOOKS)
        if (s_clk_ready_after > 0u) {
            if (i >= s_clk_ready_after) {
                ready = true;
                break;
            }
            continue;
        }
#endif
        if (((*reg) & mask) == expected) {
            ready = true;
            break;
        }
    }
    return ready;
}

KDI1_PRIV_FUNC const bsp_clock_cfg_t *bsp_clock_get_kdi1_cfg(void)
{
    /*
     * KDI-1 VOS1 Clock Configuration (architecture v1.3 Section 2; DS13313 Tables 12/39/41):
     *   HSE 25 MHz -> PLL1 (/5 x160 /2) = 400 MHz SYSCLK; D1CPRE=/1 (400 MHz CPU),
     *   HPRE=/2 (200 MHz AXI/AHB), APB1..4=/2 (100 MHz); FLASH 2 WS, WRHIGHFREQ=2 (RM0468 Table 16).
     *   PLL2 (/5 x64 /4) = 80 MHz pll2_q_ck -> FDCAN1 kernel clock.
     */
    static const bsp_clock_cfg_t s_kdi1_clock_cfg = {
        .hse_hz           = BSP_CLK_KDI1_HSE_HZ,
        .divm1            = 5u,
        .divn1            = 160u,
        .divp1            = 2u,
        .divq1            = 4u,
        .divr1            = 2u,
        .divm2            = 5u,
        .divn2            = 64u,
        .divp2            = 2u,
        .divq2            = 4u,
        .divr2            = 2u,
        .d1cpre_div       = 1u,
        .hpre_div         = 2u,
        .d1ppre_div       = 2u,
        .d2ppre1_div      = 2u,
        .d2ppre2_div      = 2u,
        .d3ppre_div       = 2u,
        .flash_latency    = 2u,
        .flash_wrhighfreq = 2u
    };

    return &s_kdi1_clock_cfg;
}

KDI1_PRIV_FUNC bool bsp_clock_compute_and_validate(const bsp_clock_cfg_t *cfg,
                                                   bsp_clock_freqs_t *out)
{
    bool ok = false;
    uint32_t dummy_code = 0u;

    if ((cfg != NULL) && (out != NULL)) {
        bool hse_ok = (cfg->hse_hz >= BSP_CLK_HSE_MIN_HZ) && (cfg->hse_hz <= BSP_CLK_HSE_MAX_HZ);

        bool pll1_div_ok = (cfg->divm1 >= 1u) && (cfg->divm1 <= 63u) &&
                           (cfg->divn1 >= 4u) && (cfg->divn1 <= 512u) &&
                           (cfg->divp1 >= 1u) && (cfg->divp1 <= 128u) &&
                           ((cfg->divp1 == 1u) || ((cfg->divp1 & 1u) == 0u)) &&
                           (cfg->divq1 >= 1u) && (cfg->divq1 <= 128u) &&
                           (cfg->divr1 >= 1u) && (cfg->divr1 <= 128u);

        bool pll2_div_ok = (cfg->divm2 >= 1u) && (cfg->divm2 <= 63u) &&
                           (cfg->divn2 >= 4u) && (cfg->divn2 <= 512u) &&
                           (cfg->divp2 >= 1u) && (cfg->divp2 <= 128u) &&
                           (cfg->divq2 >= 1u) && (cfg->divq2 <= 128u) &&
                           (cfg->divr2 >= 1u) && (cfg->divr2 <= 128u);

        bool presc_ok = encode_ahb_prescaler(cfg->d1cpre_div, &dummy_code) &&
                        encode_ahb_prescaler(cfg->hpre_div, &dummy_code) &&
                        encode_apb_prescaler(cfg->d1ppre_div, &dummy_code) &&
                        encode_apb_prescaler(cfg->d2ppre1_div, &dummy_code) &&
                        encode_apb_prescaler(cfg->d2ppre2_div, &dummy_code) &&
                        encode_apb_prescaler(cfg->d3ppre_div, &dummy_code);

        if (hse_ok && pll1_div_ok && pll2_div_ok && presc_ok) {
            /* WP1-13: require exact integer division (no truncation) and 64-bit VCO math */
            bool div_exact = ((cfg->hse_hz % cfg->divm1) == 0u) && ((cfg->hse_hz % cfg->divm2) == 0u);
            uint32_t ref1 = cfg->hse_hz / cfg->divm1;
            uint32_t ref2 = cfg->hse_hz / cfg->divm2;
            bool ref_ok = div_exact &&
                          (ref1 >= BSP_CLK_PLL_IN_MIN_HZ) && (ref1 <= BSP_CLK_PLL_IN_MAX_HZ) &&
                          (ref2 >= BSP_CLK_PLL_IN_MIN_HZ) && (ref2 <= BSP_CLK_PLL_IN_MAX_HZ);

            if (ref_ok) {
                uint64_t vco1_u64 = ((uint64_t)cfg->hse_hz * (uint64_t)cfg->divn1) / (uint64_t)cfg->divm1;
                uint64_t vco2_u64 = ((uint64_t)cfg->hse_hz * (uint64_t)cfg->divn2) / (uint64_t)cfg->divm2;
                bool vco_ok = (vco1_u64 >= BSP_CLK_VCO_WIDE_MIN_HZ) &&
                              (vco1_u64 <= BSP_CLK_VCO_WIDE_MAX_HZ) &&
                              (vco2_u64 >= BSP_CLK_VCO_WIDE_MIN_HZ) &&
                              (vco2_u64 <= BSP_CLK_VCO_WIDE_MAX_HZ);

                if (vco_ok) {
                    uint32_t vco1   = (uint32_t)vco1_u64;
                    uint32_t vco2   = (uint32_t)vco2_u64;
                    uint32_t sysclk = vco1 / cfg->divp1;
                    uint32_t cpu    = sysclk / cfg->d1cpre_div;
                    uint32_t axi    = cpu / cfg->hpre_div;
                    uint32_t pclk1  = axi / cfg->d2ppre1_div;
                    uint32_t pclk2  = axi / cfg->d2ppre2_div;
                    uint32_t pclk3  = axi / cfg->d1ppre_div;
                    uint32_t pclk4  = axi / cfg->d3ppre_div;
                    uint32_t pll2q  = vco2 / cfg->divq2;

                    /* sysclk <= 400 MHz with d1cpre_div >= 1 guarantees cpu <= 400 MHz (DS13313 Table 12) */
                    bool lim_ok = (sysclk <= BSP_CLK_VOS1_PLL_MAX_HZ) &&
                                  (axi <= BSP_CLK_VOS1_AXI_MAX_HZ) &&
                                  (pclk1 <= BSP_CLK_VOS1_PCLK_MAX_HZ) &&
                                  (pclk2 <= BSP_CLK_VOS1_PCLK_MAX_HZ) &&
                                  (pclk3 <= BSP_CLK_VOS1_PCLK_MAX_HZ) &&
                                  (pclk4 <= BSP_CLK_VOS1_PCLK_MAX_HZ) &&
                                  (pll2q <= BSP_CLK_VOS1_PLL_MAX_HZ) &&
                                  check_flash_vos1(axi, cfg->flash_latency, cfg->flash_wrhighfreq);

                    if (lim_ok) {
                        out->pll1_ref_hz = ref1;
                        out->pll1_vco_hz = vco1;
                        out->sysclk_hz   = sysclk;
                        out->cpu_hz      = cpu;
                        out->axi_hz      = axi;
                        out->hclk_hz     = axi;
                        out->pclk1_hz    = pclk1;
                        out->pclk2_hz    = pclk2;
                        out->pclk3_hz    = pclk3;
                        out->pclk4_hz    = pclk4;
                        out->pll2_ref_hz = ref2;
                        out->pll2_vco_hz = vco2;
                        out->pll2_q_hz   = pll2q;
                        ok = true;
                    }
                }
            }
        }
    }
    return ok;
}

KDI1_PRIV_FUNC bool bsp_clock_init_regs(bsp_pwr_regs_t *pwr,
                                        bsp_flash_regs_t *flash,
                                        bsp_rcc_regs_t *rcc,
                                        const bsp_clock_cfg_t *cfg)
{
    bsp_clock_freqs_t freqs;
    bool ok = false;

    if ((pwr != NULL) && (flash != NULL) && (rcc != NULL) &&
        bsp_clock_compute_and_validate(cfg, &freqs)) {
        uint32_t d1cpre_c = 0u;
        uint32_t hpre_c   = 0u;
        uint32_t d1ppre_c = 0u;
        uint32_t d2p1_c   = 0u;
        uint32_t d2p2_c   = 0u;
        uint32_t d3ppre_c = 0u;

        (void)encode_ahb_prescaler(cfg->d1cpre_div, &d1cpre_c);
        (void)encode_ahb_prescaler(cfg->hpre_div, &hpre_c);
        (void)encode_apb_prescaler(cfg->d1ppre_div, &d1ppre_c);
        (void)encode_apb_prescaler(cfg->d2ppre1_div, &d2p1_c);
        (void)encode_apb_prescaler(cfg->d2ppre2_div, &d2p2_c);
        (void)encode_apb_prescaler(cfg->d3ppre_div, &d3ppre_c);

        /* 1. LDO supply configuration (DS13313 Table 1) & VOS1 */
        pwr->CR3 = BSP_PWR_CR3_LDOEN_Msk;
        bool step_ok = wait_reg_mask(&pwr->CSR1, BSP_PWR_CSR1_ACTVOSRDY_Msk, BSP_PWR_CSR1_ACTVOSRDY_Msk);
        if (step_ok) {
            pwr->D3CR = (pwr->D3CR & ~BSP_PWR_D3CR_VOS_Msk) | BSP_PWR_D3CR_VOS1_Val;
            step_ok = wait_reg_mask(&pwr->D3CR, BSP_PWR_D3CR_VOSRDY_Msk, BSP_PWR_D3CR_VOSRDY_Msk);
        }

        /* 2. Enable HSE crystal (clear HSEBYP per WP1-13) and HSI48 */
        if (step_ok) {
            rcc->CR = (rcc->CR & ~BSP_RCC_CR_HSEBYP_Msk) | BSP_RCC_CR_HSEON_Msk | BSP_RCC_CR_HSI48ON_Msk;
            step_ok = wait_reg_mask(&rcc->CR, BSP_RCC_CR_HSERDY_Msk, BSP_RCC_CR_HSERDY_Msk);
        }
        if (step_ok) {
            /* Enable HSE Clock Security System (RM0468 Rev 3 Sec 8.7.2 p.364, Bit 19 HSECSSON) */
            rcc->CR |= BSP_RCC_CR_HSECSSON_Msk;
            step_ok = wait_reg_mask(&rcc->CR, BSP_RCC_CR_HSI48RDY_Msk, BSP_RCC_CR_HSI48RDY_Msk);
        }

        /* 3. Ensure PLL1 and PLL2 are OFF before modifying dividers (WP1-13 / RM0468 Sec 8.7.2) */
        if (step_ok) {
            if (((rcc->CR & (BSP_RCC_CR_PLL1ON_Msk | BSP_RCC_CR_PLL2ON_Msk)) != 0u)) {
                step_ok = false;
            }
        }

        /* 4. Configure PLL1 & PLL2 dividers */
        if (step_ok) {
            rcc->PLLCKSELR = BSP_RCC_PLLCKSELR_PLLSRC_HSE |
                             (cfg->divm1 << 4u) |
                             (cfg->divm2 << 12u);
            uint32_t rge1 = encode_pll_rge(freqs.pll1_ref_hz);
            uint32_t rge2 = encode_pll_rge(freqs.pll2_ref_hz);
            rcc->PLLCFGR = (rge1 << 2u) | ((uint32_t)1u << 16u) | /* DIVP1EN */
                           (rge2 << 6u) | ((uint32_t)1u << 20u);  /* DIVQ2EN */
            rcc->PLL1DIVR = ((cfg->divn1 - 1u) << 0u) |
                            ((cfg->divp1 - 1u) << 9u) |
                            ((cfg->divq1 - 1u) << 16u) |
                            ((cfg->divr1 - 1u) << 24u);
            rcc->PLL2DIVR = ((cfg->divn2 - 1u) << 0u) |
                            ((cfg->divp2 - 1u) << 9u) |
                            ((cfg->divq2 - 1u) << 16u) |
                            ((cfg->divr2 - 1u) << 24u);

            rcc->CR |= BSP_RCC_CR_PLL1ON_Msk | BSP_RCC_CR_PLL2ON_Msk;
            step_ok = wait_reg_mask(&rcc->CR, BSP_RCC_CR_PLL1RDY_Msk, BSP_RCC_CR_PLL1RDY_Msk);
        }
        if (step_ok) {
            step_ok = wait_reg_mask(&rcc->CR, BSP_RCC_CR_PLL2RDY_Msk, BSP_RCC_CR_PLL2RDY_Msk);
        }

        /* 5. Program Flash wait states, bus prescalers, FDCANSEL=PLL2Q, and switch SYSCLK to PLL1 */
        if (step_ok) {
            flash->ACR = (flash->ACR & ~(BSP_FLASH_ACR_LATENCY_Msk | BSP_FLASH_ACR_WRHIGHFREQ_Msk)) |
                         (cfg->flash_latency << BSP_FLASH_ACR_LATENCY_Pos) |
                         (cfg->flash_wrhighfreq << BSP_FLASH_ACR_WRHIGHFREQ_Pos);
            rcc->D1CFGR = (d1cpre_c << 8u) | (d1ppre_c << 4u) | hpre_c;
            rcc->D2CFGR = (d2p1_c << 4u) | (d2p2_c << 8u);
            rcc->D3CFGR = (d3ppre_c << 4u);
            rcc->D2CCIP1R = (rcc->D2CCIP1R & ~BSP_RCC_D2CCIP1R_FDCANSEL_Msk) |
                            BSP_RCC_D2CCIP1R_FDCANSEL_PLL2Q;
            rcc->CFGR = (rcc->CFGR & ~BSP_RCC_CFGR_SW_Msk) | BSP_RCC_CFGR_SW_PLL1;
            step_ok = wait_reg_mask(&rcc->CFGR, BSP_RCC_CFGR_SWS_Msk, BSP_RCC_CFGR_SWS_PLL1);
        }
        ok = step_ok;
    }
    return ok;
}

KDI1_PRIV_FUNC bool bsp_clock_css_nmi_handler_regs(const volatile uint32_t *rcc_cifr,
                                                   volatile uint32_t *rcc_cicr,
                                                   volatile uint32_t *gpiod_bsrr)
{
    bool handled = false;

    if ((rcc_cifr != NULL) && (rcc_cicr != NULL) && (gpiod_bsrr != NULL)) {
        if ((*rcc_cifr & BSP_RCC_CIFR_HSECSSF_Msk) != 0u) {
            /* Force immediate hardware SAFE_OFF: PD3 LV_EN=LOW, PD2 CAN_STB=HIGH */
            *gpiod_bsrr = BSP_PIN_LV_EN_BSRR_RST | BSP_PIN_CAN_STB_BSRR_SET;
            /* RM0468 Rev 3 Sec 8.5.4 p.324 & Sec 8.7.24 p.404: clear HSECSSF via HSECSSC */
            *rcc_cicr = BSP_RCC_CICR_HSECSSC_Msk;
            s_css_fault_latched = true;
            handled = true;
        }
    }
    return handled;
}

bool bsp_clock_css_fault_latched(void)
{
    return s_css_fault_latched;
}

#if defined(KDI1_TEST_HOOKS) || defined(KDI1_PLATFORM_TEST_HOOKS)
void bsp_clock_css_reset_latch_for_test(void)
{
    s_css_fault_latched = false;
}
#endif

#if defined(PLATFORM_TARGET_STM32H7)
KDI1_PRIV_FUNC bool bsp_clock_init(void)
{
    /* MISRA Rule 11.4 deviation DEV-101: MMIO addresses from RM0468 Table 7 */
    bsp_pwr_regs_t   *pwr   = (bsp_pwr_regs_t *)BSP_PWR_BASE_ADDR;
    bsp_flash_regs_t *flash = (bsp_flash_regs_t *)BSP_FLASH_BASE_ADDR;
    bsp_rcc_regs_t   *rcc   = (bsp_rcc_regs_t *)BSP_RCC_BASE_ADDR;
    return bsp_clock_init_regs(pwr, flash, rcc, bsp_clock_get_kdi1_cfg());
}
#endif
