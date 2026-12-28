/* Host-only TU: own RELEASE guard for every host-test define (Lead ruling, WP4-14 rule). */
#if defined(KDI1_TEST_HOOKS) && defined(BUILD_PROFILE_RELEASE)
#error "KDI1_TEST_HOOKS must not be defined in RELEASE builds"
#endif
#if defined(VBAT_TEST_HOOKS) && defined(BUILD_PROFILE_RELEASE)
#error "VBAT_TEST_HOOKS must not be defined in RELEASE builds"
#endif
#include <stddef.h>
#include "drv_adc_hw.h"
#include "drv_adc.h"
#include "fake_adc_hw.h"

#define FAKE_SLOTS (256u)
static uint32_t s_addr[FAKE_SLOTS];
static uint32_t s_val[FAKE_SLOTS];
static uint32_t s_used;
static uint32_t s_writes;
static uint32_t s_delay_us;

/* Auto-clear behaviour: ADCAL and ADRDY complete immediately unless disabled by the test. */
static bool s_cal_stuck;
static uint32_t s_fifo1[8];
static uint32_t s_fifo1_n;
static uint32_t s_fifo1_rd;
static uint32_t s_fifo2[8];
static uint32_t s_fifo2_n;
static uint32_t s_fifo2_rd;
static uint32_t s_adc2_eos_after; /* reads of ADC2 ISR remaining before EOS appears; 0 = off */
static uint32_t s_adc2_isr_reads;
/* WP3-L-02: ADC1 ADCAL stays set until the Nth poll read of ADC1 CR (0 = clears at once). */
static uint32_t s_cal_done_after;
static uint32_t s_cal_reads;

static uint32_t slot(uint32_t addr)
{
    uint32_t i;
    for (i = 0u; i < s_used; i++) {
        if (s_addr[i] == addr) {
            return i;
        }
    }
    if (s_used < FAKE_SLOTS) {
        s_addr[s_used] = addr;
        s_val[s_used] = 0u;
        s_used++;
        return s_used - 1u;
    }
    return 0u;
}

void fake_adc_reset(void)
{
    s_used = 0u;
    s_writes = 0u;
    s_delay_us = 0u;
    s_cal_stuck = false;
    s_fifo1_n = 0u;
    s_fifo1_rd = 0u;
    s_fifo2_n = 0u;
    s_fifo2_rd = 0u;
    s_adc2_eos_after = 0u;
    s_adc2_isr_reads = 0u;
    s_cal_done_after = 0u;
    s_cal_reads = 0u;
}

void fake_adc_set(uint32_t addr, uint32_t v) { s_val[slot(addr)] = v; }
uint32_t fake_adc_get(uint32_t addr) { return s_val[slot(addr)]; }
uint32_t fake_adc_writes(void) { return s_writes; }
uint32_t fake_adc_delay_us(void) { return s_delay_us; }
void fake_adc_set_cal_stuck(bool stuck) { s_cal_stuck = stuck; }

void fake_adc_set_cal_done_after(uint32_t reads) { s_cal_done_after = reads; s_cal_reads = 0u; }

void fake_adc_set_adc2_eos_after(uint32_t reads) { s_adc2_eos_after = reads; s_adc2_isr_reads = 0u; }

void fake_adc_push_dr1(uint32_t v)
{
    if (s_fifo1_n < 8u) {
        s_fifo1[s_fifo1_n] = v;
        s_fifo1_n++;
    }
}

void fake_adc_push_dr2(uint32_t v)
{
    if (s_fifo2_n < 8u) {
        s_fifo2[s_fifo2_n] = v;
        s_fifo2_n++;
    }
}

uint32_t drv_adc_hw_read32(uint32_t addr)
{
    uint32_t v = s_val[slot(addr)];
    if (addr == (DRV_ADC1_BASE + DRV_ADC_DR_OFFS)) {
        v = 0u;
        if (s_fifo1_rd < s_fifo1_n) {
            v = s_fifo1[s_fifo1_rd];
            s_fifo1_rd++;
        }
    } else if ((addr == (DRV_ADC2_BASE + DRV_ADC_ISR_OFFS)) && (s_adc2_eos_after != 0u)) {
        s_adc2_isr_reads++;
        if (s_adc2_isr_reads >= s_adc2_eos_after) {
            v |= DRV_ADC_ISR_EOS;
        }
    }
    if (addr == (DRV_ADC2_BASE + DRV_ADC_DR_OFFS)) {
        v = 0u;
        if (s_fifo2_rd < s_fifo2_n) {
            v = s_fifo2[s_fifo2_rd];
            s_fifo2_rd++;
        }
    } else if ((addr == (DRV_ADC1_BASE + DRV_ADC_CR_OFFS)) ||
               (addr == (DRV_ADC2_BASE + DRV_ADC_CR_OFFS))) {
        if (!s_cal_stuck) {
            if ((addr == (DRV_ADC1_BASE + DRV_ADC_CR_OFFS)) && (s_cal_done_after != 0u) &&
                ((v & DRV_ADC_CR_ADCAL) != 0u)) {
                s_cal_reads++;
                if (s_cal_reads >= s_cal_done_after) {
                    v &= ((uint32_t)~DRV_ADC_CR_ADCAL);
                }
            } else {
                v &= ((uint32_t)~DRV_ADC_CR_ADCAL);
            }
        }
    } else if ((addr == (DRV_ADC1_BASE + DRV_ADC_ISR_OFFS)) ||
               (addr == (DRV_ADC2_BASE + DRV_ADC_ISR_OFFS))) {
        if (!s_cal_stuck) {
            v |= DRV_ADC_ISR_ADRDY;
        }
    } else {
        /* stored value */
    }
    return v;
}

void drv_adc_hw_write32(uint32_t addr, uint32_t value)
{
    s_writes++;
    if ((addr == (DRV_ADC1_BASE + DRV_ADC_ISR_OFFS)) ||
        (addr == (DRV_ADC2_BASE + DRV_ADC_ISR_OFFS))) {
        /* rc_w1 flags */
        s_val[slot(addr)] &= ((uint32_t)~value);
    } else {
        s_val[slot(addr)] = value;
    }
}

void drv_adc_hw_delay_us(uint32_t us) { s_delay_us += us; }
