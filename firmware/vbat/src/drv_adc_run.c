#include <stddef.h>
#include "drv_adc.h"
#include "drv_adc_hw.h"
#include "osal.h"
#include "vbat_bsp_if.h"

/*
 * KDI-1 WP3 ADC1 scan + ADC2 VREFINT driver (Phase B).
 * - ADC1 converts PA0 (ADC1_INP16), plus PA6 (ADC12_INP3) on REV_D, on TIM6 TRGO at 50 Hz.
 * - VREFINT is converted by ADC2 on VINP[17] (RM0468 Rev 3 Table 223 p.979), same TIM6 TRGO.
 * - No DMA (Lead ruling 3): ADC1 end-of-sequence interrupt reads the ADC_DR FIFO.
 * - AWD1 interrupt records a sticky event via vbat_on_awd_event (no callback, Lead ruling 2).
 * VREFINT on ADC2 VINP[17] via SYSCFG_ADC2ALT is FINAL (Lead ruling): RM0468 Rev 3
 * Table 223 p.979; VREFEN in ADC3_CCR, section 28.4.34 note p.1054. WP1 BSP sets both.
 * WP3-03 / AC-W3-02: this file touches only ADC1, ADC2 and TIM6.
 */

#include "drv_adc_cfg.h"
bool drv_adc_init(void);
void drv_adc_irq_handler(void);
uint32_t drv_adc_vrefint_cal(void);

static void set_bits(uint32_t addr, uint32_t mask)
{
    drv_adc_hw_write32(addr, drv_adc_hw_read32(addr) | mask);
}

/* Poll until (reg & mask) == want. Bounded by DRV_ADC_POLL_LIMIT iterations. */
static bool poll_bits(uint32_t addr, uint32_t mask, uint32_t want)
{
    uint32_t n;
    bool done = false;
    for (n = 0u; n < DRV_ADC_POLL_LIMIT; n++) {
        if ((drv_adc_hw_read32(addr) & mask) == want) {
            done = true;
            break;
        }
    }
    return done;
}

/* Exit deep power-down, start regulator, calibrate (offset + linearity), enable.
 * RM0468 Rev 3 sections 28.4.6 and 28.4.8 (calibration procedure steps 1-5). */
static bool adc_power_cal_enable(uint32_t base)
{
    const uint32_t cr = base + DRV_ADC_CR_OFFS;
    const uint32_t isr = base + DRV_ADC_ISR_OFFS;
    uint32_t v;
    bool ok;

    v = drv_adc_hw_read32(cr);
    v &= ((uint32_t)~DRV_ADC_CR_DEEPPWD);
    drv_adc_hw_write32(cr, v);
    set_bits(cr, DRV_ADC_CR_ADVREGEN);
    drv_adc_hw_delay_us(DRV_ADC_VREG_DELAY_US);

    /* Single-ended offset calibration plus linearity calibration (ADCALDIF=0, ADCALLIN=1). */
    v = drv_adc_hw_read32(cr);
    v &= ((uint32_t)~DRV_ADC_CR_ADCALDIF);
    v |= DRV_ADC_CR_ADCALLIN | DRV_ADC_CR_ADCAL;
    drv_adc_hw_write32(cr, v);
    ok = poll_bits(cr, DRV_ADC_CR_ADCAL, 0u);

    if (ok) {
        v = drv_adc_hw_read32(cr);
        v |= DRV_ADC_CR_BOOST_ALL;
        drv_adc_hw_write32(cr, v);
        drv_adc_hw_write32(isr, DRV_ADC_ISR_ADRDY);
        set_bits(cr, DRV_ADC_CR_ADEN);
        ok = poll_bits(isr, DRV_ADC_ISR_ADRDY, DRV_ADC_ISR_ADRDY);
    }
    return ok;
}

uint32_t drv_adc_vrefint_cal(void)
{
    return drv_adc_hw_read32(DRV_VREFINT_CAL_ADDR) & 0xFFFFu;
}

bool drv_adc_init(void)
{
    drv_adc_cfg_image_t img;
    uint32_t lt = 0u;
    uint32_t ht = 0u;
    bool ok;

    /* WP3-03: RCC, GPIO, SYSCFG_ADC2ALT, ADC3_CCR.VREFEN and NVIC are WP1 BSP work.
     * Refuse to start unless WP1 reports that pre-scheduler setup is done. */
    ok = vbat_bsp_prestart_check();

    if (ok) {

    /* ADC clock: synchronous adc_sclk/4. adc_sclk = sys_ck/2 = 200 MHz (HPRE /2), so 50 MHz.
     * RM0468 Rev 3 section 28.7.2 CKMODE. Interpretation of the extra /2 to the analog block
     * is UNVERIFIED. */
    {
        uint32_t ccr = drv_adc_hw_read32(DRV_ADC12_COMMON_BASE + DRV_ADC12_CCR_OFFS);
        ccr = (ccr & ((uint32_t)~DRV_ADC_CCR_CKMODE_MSK)) | (DRV_ADC_CCR_CKMODE_DIV4 << DRV_ADC_CCR_CKMODE_POS);
        drv_adc_hw_write32(DRV_ADC12_COMMON_BASE + DRV_ADC12_CCR_OFFS, ccr);
    }

    /* img is a local object, so drv_adc_build_config cannot fail here (it fails only on NULL). */
    (void)drv_adc_build_config(&img);
    ok = adc_power_cal_enable(DRV_ADC1_BASE);
    if (ok) {
        ok = adc_power_cal_enable(DRV_ADC2_BASE);
        /* AWD thresholds for nominal VDDA 3300 mV. Updated... left at nominal: VDDA tracking UNVERIFIED. */
        /* Arguments are compile-time constants with a non-NULL output, so both calls succeed. */
        (void)vbat_awd_threshold_reg(VBAT_AWD_LOW_LIMIT_MV, VBAT_VREFINT_CAL_VDDA_MV, &lt);
        (void)vbat_awd_threshold_reg(VBAT_AWD_HIGH_LIMIT_MV, VBAT_VREFINT_CAL_VDDA_MV, &ht);
    }
    if (ok) {
        drv_adc_hw_write32(DRV_ADC1_BASE + DRV_ADC_CFGR_OFFS, img.adc1_cfgr);
        drv_adc_hw_write32(DRV_ADC1_BASE + DRV_ADC_SMPR1_OFFS, img.adc1_smpr1);
        drv_adc_hw_write32(DRV_ADC1_BASE + DRV_ADC_SMPR2_OFFS, img.adc1_smpr2);
        drv_adc_hw_write32(DRV_ADC1_BASE + DRV_ADC_SQR1_OFFS, img.adc1_sqr1);
        drv_adc_hw_write32(DRV_ADC1_BASE + DRV_ADC_PCSEL_OFFS, img.adc1_pcsel);
        drv_adc_hw_write32(DRV_ADC1_BASE + DRV_ADC_LTR1_OFFS, lt);
        drv_adc_hw_write32(DRV_ADC1_BASE + DRV_ADC_HTR1_OFFS, ht);

        drv_adc_hw_write32(DRV_ADC2_BASE + DRV_ADC_CFGR_OFFS, img.adc2_cfgr);
        drv_adc_hw_write32(DRV_ADC2_BASE + DRV_ADC_SMPR2_OFFS, img.adc2_smpr2);
        drv_adc_hw_write32(DRV_ADC2_BASE + DRV_ADC_SQR1_OFFS, img.adc2_sqr1);
        drv_adc_hw_write32(DRV_ADC2_BASE + DRV_ADC_PCSEL_OFFS, img.adc2_pcsel);

        drv_adc_hw_write32(DRV_ADC1_BASE + DRV_ADC_ISR_OFFS,
                           DRV_ADC_ISR_EOS | DRV_ADC_ISR_OVR | DRV_ADC_ISR_AWD1);
        drv_adc_hw_write32(DRV_ADC1_BASE + DRV_ADC_IER_OFFS,
                           DRV_ADC_IER_EOSIE | DRV_ADC_IER_OVRIE | DRV_ADC_IER_AWD1IE);

        set_bits(DRV_ADC2_BASE + DRV_ADC_CR_OFFS, DRV_ADC_CR_ADSTART);
        set_bits(DRV_ADC1_BASE + DRV_ADC_CR_OFFS, DRV_ADC_CR_ADSTART);


        /* TIM6: 50 Hz, update event as TRGO. Load PSC/ARR with UG (section 47.4.5). */
        drv_adc_hw_write32(DRV_TIM6_BASE + DRV_TIM6_PSC_OFFS, img.tim6_psc);
        drv_adc_hw_write32(DRV_TIM6_BASE + DRV_TIM6_ARR_OFFS, img.tim6_arr);
        drv_adc_hw_write32(DRV_TIM6_BASE + DRV_TIM6_CR2_OFFS, img.tim6_cr2);
        drv_adc_hw_write32(DRV_TIM6_BASE + DRV_TIM6_EGR_OFFS, DRV_TIM6_EGR_UG);
        set_bits(DRV_TIM6_BASE + DRV_TIM6_CR1_OFFS, DRV_TIM6_CR1_CEN);
    }
    }
    return ok;
}

void drv_adc_irq_handler(void)
{
    const uint32_t isr1 = drv_adc_hw_read32(DRV_ADC1_BASE + DRV_ADC_ISR_OFFS);

    if ((isr1 & DRV_ADC_ISR_AWD1) != 0u) {
        drv_adc_hw_write32(DRV_ADC1_BASE + DRV_ADC_ISR_OFFS, DRV_ADC_ISR_AWD1);
        vbat_on_awd_event();
    }

    if ((isr1 & (DRV_ADC_ISR_EOS | DRV_ADC_ISR_OVR)) != 0u) {
        vbat_scan_t scan;
        uint32_t isr2 = drv_adc_hw_read32(DRV_ADC2_BASE + DRV_ADC_ISR_OFFS);
        uint32_t d;
        const bool eos1 = ((isr1 & DRV_ADC_ISR_EOS) != 0u);

        /* WP3-07: ADC1 and ADC2 start on the same TIM6 TRGO but finish independently.
         * When ADC1 EOS is set and ADC2 EOS is not yet, wait a bounded time for ADC2. */
        if (eos1 && ((isr2 & DRV_ADC_ISR_EOS) == 0u)) {
            uint32_t n;
            for (n = 0u; n < DRV_ADC2_EOS_WAIT_LIMIT; n++) {
                isr2 = drv_adc_hw_read32(DRV_ADC2_BASE + DRV_ADC_ISR_OFFS);
                if ((isr2 & DRV_ADC_ISR_EOS) != 0u) {
                    break;
                }
            }
        }

        scan.pa0_raw = 0u;
        scan.vrefint_raw = 0u;
        scan.vrefint_cal = (uint16_t)drv_adc_vrefint_cal();
        scan.adc_ok = ((isr1 & DRV_ADC_ISR_OVR) == 0u);
        scan.now_ms = osal_tick_ms();

        /* ADC_DR is an eight-stage FIFO (RM0468 Rev 3 section 28.4.27, overrun text p.1021).
         * Sequence order: SQ1 = PA0, SQ2 = PA6 (REV_D).
         * WP3-07: pop the sequence only when EOS shows the sequence completed. */
        if (eos1) {
            d = drv_adc_hw_read32(DRV_ADC1_BASE + DRV_ADC_DR_OFFS);
            scan.pa0_raw = (uint16_t)(d & 0xFFFFu);
#if (KDI1_BOARD_REV_D != 0)
            d = drv_adc_hw_read32(DRV_ADC1_BASE + DRV_ADC_DR_OFFS);
            scan.pa6_raw = (uint16_t)(d & 0xFFFFu);
#endif
        }
#if (KDI1_BOARD_REV_D != 0)
        /* Equivalent to (adc_ok && eos1): adc_ok is false whenever OVR is set, and the
         * handler only reaches here with EOS or OVR, so !eos1 already implies !adc_ok. */
        scan.pa6_read_ok = eos1;
        if (!scan.adc_ok) {
            scan.pa6_read_ok = false;
        }
        /* PD5 belongs to WP1 (ED-11): read through the BSP hook. */
        scan.pd5_active = false;
        scan.pd5_read_ok = vbat_bsp_pd5_read(&scan.pd5_active);
#endif
        if ((isr2 & DRV_ADC_ISR_EOS) != 0u) {
            d = drv_adc_hw_read32(DRV_ADC2_BASE + DRV_ADC_DR_OFFS);
            scan.vrefint_raw = (uint16_t)(d & 0xFFFFu);
            drv_adc_hw_write32(DRV_ADC2_BASE + DRV_ADC_ISR_OFFS, DRV_ADC_ISR_EOS);
        } else {
            scan.adc_ok = false;
        }
        drv_adc_hw_write32(DRV_ADC1_BASE + DRV_ADC_ISR_OFFS, DRV_ADC_ISR_EOS | DRV_ADC_ISR_OVR);
        (void)vbat_on_scan(&scan);
    }
}
