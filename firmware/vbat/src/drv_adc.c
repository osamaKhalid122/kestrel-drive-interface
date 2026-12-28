#include <stddef.h>
#include "drv_adc.h"

#include "drv_adc_cfg.h"

bool drv_adc_build_config(drv_adc_cfg_image_t *img)
{
    bool ok = false;

    if (img != NULL) {
        const uint32_t smp = VBAT_ADC_SMP_810_5_CODE;
        uint32_t cfgr;

        cfgr = (DRV_ADC_CFGR_RES_12B << DRV_ADC_CFGR_RES_POS) |
               ((uint32_t)DRV_ADC_CFGR_EXTSEL_TIM6 << DRV_ADC_CFGR_EXTSEL_POS) |
               ((uint32_t)DRV_ADC_CFGR_EXTEN_RISE << DRV_ADC_CFGR_EXTEN_POS) |
               ((uint32_t)DRV_ADC_CH_PA0_VBAT << DRV_ADC_CFGR_AWD1CH_POS) |
               DRV_ADC_CFGR_AWD1EN |
               DRV_ADC_CFGR_AWD1SGL;

        img->adc1_cfgr = cfgr;
        img->adc1_smpr2 = smp << DRV_ADC_SMPR2_SMP16_POS;
#if (KDI1_BOARD_REV_D != 0)
        /* Sequence: SQ1 = PA0 (16), SQ2 = PA6 (3); L = 1 (2 conversions). SQ2 bits 16:12. */
        img->adc1_smpr1 = smp << DRV_ADC_SMPR1_SMP3_POS;
        img->adc1_sqr1 = (DRV_ADC_CH_PA0_VBAT << 6u) | ((uint32_t)DRV_ADC_CH_PA6_LV_OUT << 12u) | 1u;
        img->adc1_pcsel = (1uL << DRV_ADC_CH_PA0_VBAT) | (1uL << DRV_ADC_CH_PA6_LV_OUT);
#else
        img->adc1_smpr1 = 0u;
        img->adc1_sqr1 = (DRV_ADC_CH_PA0_VBAT << 6u); /* L = 0: 1 conversion */
        img->adc1_pcsel = (1uL << DRV_ADC_CH_PA0_VBAT);
#endif
        /* ADC2: VREFINT on VINP[17], same TIM6 trigger, same sample time. */
        img->adc2_cfgr = (DRV_ADC_CFGR_RES_12B << DRV_ADC_CFGR_RES_POS) |
                         ((uint32_t)DRV_ADC_CFGR_EXTSEL_TIM6 << DRV_ADC_CFGR_EXTSEL_POS) |
                         ((uint32_t)DRV_ADC_CFGR_EXTEN_RISE << DRV_ADC_CFGR_EXTEN_POS);
        img->adc2_smpr2 = smp << DRV_ADC_SMPR2_SMP17_POS;
        img->adc2_sqr1 = (DRV_ADC2_CH_VREFINT << 6u);
        img->adc2_pcsel = (1uL << DRV_ADC2_CH_VREFINT);

        img->tim6_psc = DRV_TIM6_PSC;
        img->tim6_arr = DRV_TIM6_ARR;
        img->tim6_cr2 = DRV_TIM6_CR2_MMS_UPDATE << DRV_TIM6_CR2_MMS_POS;
        ok = true;
    }
    return ok;
}
