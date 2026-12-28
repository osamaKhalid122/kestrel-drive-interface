#ifndef KDI1_DRV_ADC_CFG_H
#define KDI1_DRV_ADC_CFG_H

#include <stdbool.h>
#include <stdint.h>

/* Configuration image computed without touching registers, so it is host-testable.
 * Private to WP3 (src/drv_adc.c builds it, src/drv_adc_run.c programs it). */
typedef struct {
    uint32_t adc1_cfgr;
    uint32_t adc1_smpr1;
    uint32_t adc1_smpr2;
    uint32_t adc1_sqr1;
    uint32_t adc1_pcsel;
    uint32_t adc2_cfgr;
    uint32_t adc2_smpr2;
    uint32_t adc2_sqr1;
    uint32_t adc2_pcsel;
    uint32_t tim6_psc;
    uint32_t tim6_arr;
    uint32_t tim6_cr2;
} drv_adc_cfg_image_t;

bool drv_adc_build_config(drv_adc_cfg_image_t *img);

#endif /* KDI1_DRV_ADC_CFG_H */
