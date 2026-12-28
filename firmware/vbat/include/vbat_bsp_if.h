/*
 * KDI-1 WP3 VBAT - WP3-local BSP hook interface (WP3-03 / AC-W3-02, Lead confirmed).
 * Modeled on WP5 eth_bsp_if.h.
 *
 * WP1 BSP init, before the scheduler starts, owns and performs:
 *   - RCC clocks: ADC12 (RCC_AHB1ENR ADC12EN), ADC3 (RCC_AHB4ENR ADC3EN),
 *     GPIOA/GPIOD (RCC_AHB4ENR), TIM6 (RCC_APB1LENR TIM6EN), SYSCFG (RCC_APB4ENR SYSCFGEN).
 *   - GPIO modes: PA0 analog; on rev D PA6 analog and PD5 input; GPIOD locked via GPIOD_LCKR
 *     (ED-11: GPIOD is owned exclusively by WP1).
 *   - VREFINT path (FINAL, Lead ruling): ADC3_CCR bit 22 VREFEN = 1 (RM0468 Rev 3 section
 *     28.4.34 note p.1054) and SYSCFG_ADC2ALT bit 1 ADC2_ROUT1 = 1 (RM0468 Rev 3 Table 223
 *     p.979, section 12.4.10 p.537), then the VREFINT startup wait.
 *   - NVIC: priority and enable of the ADC1/ADC2 interrupt (position 18), routed to
 *     drv_adc_irq_handler().
 * WP3 (src/drv_adc_run.c) touches only ADC1, ADC2 (including the ADC12 common registers)
 * and TIM6.
 *
 * Hooks implemented by WP1 (target) or tests/vbat_bsp_stub.c (host):
 *   vbat_bsp_prestart_check(): true when all of the above is done. drv_adc_init() refuses
 *     to start when it returns false.
 *   vbat_bsp_pd5_read(): rev D OV_FAULT_MCU level on PD5 (read-only, WP1-owned port).
 */
#ifndef KDI1_VBAT_BSP_IF_H
#define KDI1_VBAT_BSP_IF_H

#include <stdbool.h>

bool vbat_bsp_prestart_check(void);
bool vbat_bsp_pd5_read(bool *active);

#endif /* KDI1_VBAT_BSP_IF_H */
