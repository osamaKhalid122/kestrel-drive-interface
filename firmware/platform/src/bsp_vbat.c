#include "bsp_vbat.h"
#include "vbat_bsp_if.h"
#include "bsp_config.h"
#include <stddef.h>

/*
 * KDI-1 WP1 Privileged VBAT Hardware Setup & vbat_bsp_if.h Implementation (AC-W3-02)
 *
 * Citations:
 *   - RM0468 Rev 3 Sec 8.7.40/42/44/47 (RCC), Sec 12.4.10 p.537-538 (SYSCFG_ADC2ALT),
 *     Table 223 p.979 (VREFINT on ADC2 VINP[17]), Sec 28.4.34 p.1054 & Sec 28.7.2 p.1092
 *     (ADC3_CCR.VREFEN), Table 154 (ADC1_2 IRQ 18, EXTI9_5 IRQ 23).
 *   - PM0253 Sec 4.3.2 (NVIC ISER0 / IPR).
 *   - WP1-P2-08: PD5 (OV_FAULT_MCU) Input mode & single LCKR are owned by bsp_pins_init_regs()
 *     inside its PRIMASK-protected GPIOD configure-then-lock sequence.
 */

#define BSP_VBAT_PA0_MODE_Msk    (0x00000003u) /* PA0 MODER[1:0]   = 0b11 Analog */
#define BSP_VBAT_PA6_MODE_Msk    (0x00003000u) /* PA6 MODER[13:12] = 0b11 Analog (Rev D) */
#define BSP_VBAT_PA0_LOCK_BIT    ((uint16_t)0x0001u)
#define BSP_VBAT_PA6_LOCK_BIT    ((uint16_t)0x0040u)
#define BSP_VBAT_PD5_IDR_Msk     (0x00000020u) /* GPIOD_IDR bit 5 = PD5 OV_FAULT_MCU */

static bool                   s_vbat_hw_ready = false;
static const bsp_gpio_regs_t *s_vbat_gpiod    = NULL;

#if defined(KDI1_PLATFORM_TEST_HOOKS)
void bsp_vbat_test_reset(void)
{
    s_vbat_hw_ready = false;
    s_vbat_gpiod    = NULL;
}
#endif

void bsp_vbat_bind_pd5_gpio(const bsp_gpio_regs_t *gpiod)
{
    s_vbat_gpiod = gpiod;
}

KDI1_PRIV_FUNC bool bsp_vbat_hw_init_regs(const bsp_vbat_hw_regs_t *hw)
{
    bool ok = false;

    if ((hw != NULL) &&
        (hw->rcc_ahb1enr != NULL) && (hw->rcc_ahb4enr != NULL) &&
        (hw->rcc_apb1lenr != NULL) && (hw->rcc_apb4enr != NULL) &&
        (hw->syscfg_adc2alt != NULL) && (hw->adc3_ccr != NULL) &&
        (hw->gpioa != NULL) && (hw->gpiod != NULL) &&
        (hw->nvic_iser0 != NULL) && (hw->nvic_ipr != NULL)) {

        /* 1. Enable RCC clocks: ADC12, ADC3, TIM6, SYSCFG, GPIOA, GPIOD */
        *hw->rcc_ahb1enr  |= BSP_RCC_AHB1ENR_ADC12EN_Msk;
        *hw->rcc_ahb4enr  |= (BSP_RCC_AHB4ENR_GPIOAEN_Msk |
                              BSP_RCC_AHB4ENR_GPIODEN_Msk |
                              BSP_RCC_AHB4ENR_ADC3EN_Msk);
        *hw->rcc_apb1lenr |= BSP_RCC_APB1LENR_TIM6EN_Msk;
        *hw->rcc_apb4enr  |= BSP_RCC_APB4ENR_SYSCFGEN_Msk;

        /* 2. Configure GPIOA PA0 (VBAT_SENSE) Analog, no pull */
        hw->gpioa->MODER |= BSP_VBAT_PA0_MODE_Msk;
        hw->gpioa->PUPDR &= ~BSP_VBAT_PA0_MODE_Msk;
        uint16_t gpioa_lock_mask = BSP_VBAT_PA0_LOCK_BIT;

#if (KDI1_BOARD_REV_D != 0)
        /* Rev D: PA6 (LV_OUT_SENSE) Analog, no pull.
         * WP1-P2-08: PD5 (OV_FAULT_MCU) Input mode & single LCKR are owned by bsp_pins_init_regs()
         * inside its PRIMASK-protected GPIOD configure-then-lock sequence. */
        hw->gpioa->MODER |= BSP_VBAT_PA6_MODE_Msk;
        hw->gpioa->PUPDR &= ~BSP_VBAT_PA6_MODE_Msk;
        gpioa_lock_mask |= BSP_VBAT_PA6_LOCK_BIT;
#endif

        /* 3. Route VREFINT to ADC2 VINP[17] (SYSCFG_ADC2ALT.ADC2_ROUT1 = 1) & enable VREFEN */
        *hw->syscfg_adc2alt |= BSP_SYSCFG_ADC2ALT_ROUT1_Msk;
        *hw->adc3_ccr       |= BSP_ADC3_CCR_VREFEN_Msk;

        /* 4. Lock PA0 (+ PA6 on Rev D) via ED-11 LCKR sequence */
        bool locked = bsp_gpio_lock_port(hw->gpioa, gpioa_lock_mask);

        /* 5. Configure NVIC priority and enable ADC1_2 (IRQ 18) and EXTI9_5 (IRQ 23) */
        if (locked) {
            hw->nvic_ipr[BSP_IRQ_ADC1_2] = BSP_VBAT_IRQ_PRIO_ENCODED;
            uint32_t iser_mask = ((uint32_t)1u << BSP_IRQ_ADC1_2);
#if (KDI1_BOARD_REV_D != 0)
            hw->nvic_ipr[BSP_IRQ_EXTI9_5] = BSP_VBAT_IRQ_PRIO_ENCODED;
            iser_mask |= ((uint32_t)1u << BSP_IRQ_EXTI9_5);
#endif
            *hw->nvic_iser0 |= iser_mask;
            s_vbat_gpiod    = hw->gpiod;
            s_vbat_hw_ready = true;
            ok = true;
        }
    }
    return ok;
}

bool vbat_bsp_prestart_check(void)
{
    return s_vbat_hw_ready;
}

bool vbat_bsp_pd5_read(bool *active)
{
    bool ok = false;

    if ((active != NULL) && (s_vbat_gpiod != NULL)) {
        *active = ((s_vbat_gpiod->IDR & BSP_VBAT_PD5_IDR_Msk) != 0u);
        ok = true;
    }
    return ok;
}
