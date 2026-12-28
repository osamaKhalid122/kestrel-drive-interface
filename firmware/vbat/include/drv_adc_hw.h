#ifndef KDI1_DRV_ADC_HW_H
#define KDI1_DRV_ADC_HW_H

#include <stdbool.h>
#include <stdint.h>

/*
 * KDI-1 WP3 thin hardware layer for ADC1/ADC2 + TIM6 (Phase B).
 * All register access goes through drv_adc_hw_read32/write32 so host tests use a fake.
 * Target implementation: src/drv_adc_hw_target.c. Host fake: tests/fake_adc_hw.c.
 */

uint32_t drv_adc_hw_read32(uint32_t addr);
void     drv_adc_hw_write32(uint32_t addr, uint32_t value);
/* Busy-wait of at least us microseconds (target: cycle loop, UNVERIFIED timing). */
void     drv_adc_hw_delay_us(uint32_t us);

#endif /* KDI1_DRV_ADC_HW_H */
