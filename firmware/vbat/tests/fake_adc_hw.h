#ifndef KDI1_FAKE_ADC_HW_H
#define KDI1_FAKE_ADC_HW_H
#include <stdbool.h>
#include <stdint.h>
void fake_adc_reset(void);
void fake_adc_set(uint32_t addr, uint32_t v);
uint32_t fake_adc_get(uint32_t addr);
uint32_t fake_adc_writes(void);
uint32_t fake_adc_delay_us(void);
void fake_adc_set_cal_stuck(bool stuck);
void fake_adc_set_adc2_eos_after(uint32_t reads);
void fake_adc_set_cal_done_after(uint32_t reads);
void fake_adc_push_dr1(uint32_t v);
void fake_adc_push_dr2(uint32_t v);
#endif
