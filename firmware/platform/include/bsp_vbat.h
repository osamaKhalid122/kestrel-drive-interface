#ifndef KDI1_BSP_VBAT_H
#define KDI1_BSP_VBAT_H

#include <stdbool.h>
#include <stdint.h>
#include "bsp_pins.h"
#include "vbat_bsp_if.h"

/*
 * KDI-1 WP1 Privileged VBAT Hardware Setup (Lead AC-W3-02, pre-scheduler ONLY)
 *
 * Citations (all verified directly from RM0468 Rev 3 & PM0253):
 *   - RCC_AHB1ENR  (0x580244D8, RM0468 Sec 8.7.40 p.434): Bit 5  ADC12EN.
 *   - RCC_AHB4ENR  (0x580244E0, RM0468 Sec 8.7.42 p.438): Bit 0  GPIOAEN, Bit 3 GPIODEN, Bit 24 ADC3EN.
 *   - RCC_APB1LENR (0x580244E8, RM0468 Sec 8.7.44 p.441): Bit 4  TIM6EN.
 *   - RCC_APB4ENR  (0x580244F4, RM0468 Sec 8.7.47 p.450): Bit 1  SYSCFGEN.
 *   - SYSCFG_ADC2ALT (0x58000430, RM0468 Sec 12.4.10 p.538 & Table 223 p.979):
 *       Bit 1 ADC2_ROUT1 = 1 connects VREFINT to ADC2 VINP[17].
 *   - ADC3_CCR (0x58026308, RM0468 Sec 28.7.2 p.1092 & Sec 28.4.34 note p.1054):
 *       Bit 22 VREFEN = 1 enables VREFINT channel.
 *   - NVIC (PM0253 Sec 4.3.2 & RM0468 Table 154):
 *       ADC1_2 IRQ = 18 (ISER0 bit 18), EXTI9_5 IRQ (PD5 = EXTI5) = 23 (ISER0 bit 23).
 *   - GPIOA PA0 (VBAT_SENSE) & PA6 (Rev D LV_OUT_SENSE): Analog mode + LCKR.
 *   - GPIOD PD5 (Rev D OV_FAULT_MCU): Input mode + LCKR (no pull).
 *
 * Hook prototypes are final and match vendored WP3 include/vbat_bsp_if.h (sha256 9a8ab4a6).
 */

#define BSP_RCC_AHB1ENR_ADC12EN_Msk    (0x00000020u) /* Bit 5 */
#define BSP_RCC_AHB4ENR_GPIOAEN_Msk    (0x00000001u) /* Bit 0 */
#define BSP_RCC_AHB4ENR_GPIODEN_Msk    (0x00000008u) /* Bit 3 */
#define BSP_RCC_AHB4ENR_ADC3EN_Msk     (0x01000000u) /* Bit 24 */
#define BSP_RCC_APB1LENR_TIM6EN_Msk    (0x00000010u) /* Bit 4 */
#define BSP_RCC_APB4ENR_SYSCFGEN_Msk   (0x00000002u) /* Bit 1 */

#define BSP_SYSCFG_ADC2ALT_ADDR        (0x58000430u)
#define BSP_SYSCFG_ADC2ALT_ROUT1_Msk   (0x00000002u) /* Bit 1: VREFINT -> ADC2 VINP[17] */

#define BSP_ADC3_CCR_ADDR              (0x58026308u)
#define BSP_ADC3_CCR_VREFEN_Msk        (0x00400000u) /* Bit 22: VREFINT enable */

#define BSP_NVIC_ISER0_ADDR            (0xE000E100u)
#define BSP_NVIC_IPR_BASE_ADDR         (0xE000E400u)
#define BSP_IRQ_ADC1_2                 (18u)         /* RM0468 Table 154 */
#define BSP_IRQ_EXTI9_5                (23u)         /* RM0468 Table 154 (PD5 = EXTI5) */
#define BSP_VBAT_IRQ_PRIO_ENCODED      (0x50u)       /* Prio 5 in top 4 bits (UNVERIFIED until FreeRTOSConfig) */

typedef struct {
    volatile uint32_t *rcc_ahb1enr;
    volatile uint32_t *rcc_ahb4enr;
    volatile uint32_t *rcc_apb1lenr;
    volatile uint32_t *rcc_apb4enr;
    volatile uint32_t *syscfg_adc2alt;
    volatile uint32_t *adc3_ccr;
    bsp_gpio_regs_t   *gpioa;
    bsp_gpio_regs_t   *gpiod;
    volatile uint32_t *nvic_iser0;
    volatile uint8_t  *nvic_ipr;     /* At least 24 bytes (indices 0..23) */
} bsp_vbat_hw_regs_t;

/*
 * Privileged pre-scheduler VBAT hardware initialization (AC-W3-02).
 * Configures RCC clocks, PA0/PA6/PD5 GPIO modes + LCKR, SYSCFG_ADC2ALT.ADC2_ROUT1,
 * ADC3_CCR.VREFEN, and NVIC priority/enable for ADC1_2 (IRQ 18) and EXTI9_5 (IRQ 23).
 * @context Privileged pre-scheduler BSP init ONLY.
 */
bool bsp_vbat_hw_init_regs(const bsp_vbat_hw_regs_t *hw);
void bsp_vbat_bind_pd5_gpio(const bsp_gpio_regs_t *gpiod);
#if defined(KDI1_PLATFORM_TEST_HOOKS)
void bsp_vbat_test_reset(void);
#endif


#if (defined(KDI1_TEST_HOOKS) || defined(KDI1_PLATFORM_TEST_HOOKS)) && defined(BUILD_PROFILE_RELEASE)
#error "WP1-P2-06: Test hook defines (KDI1_TEST_HOOKS / KDI1_PLATFORM_TEST_HOOKS) are forbidden in RELEASE builds"
#endif

#endif /* KDI1_BSP_VBAT_H */
