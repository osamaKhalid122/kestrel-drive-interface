/* Host-only TU: own RELEASE guard for every host-test define (Lead ruling, WP4-14 rule). */
#if defined(KDI1_TEST_HOOKS) && defined(BUILD_PROFILE_RELEASE)
#error "KDI1_TEST_HOOKS must not be defined in RELEASE builds"
#endif
#if defined(VBAT_TEST_HOOKS) && defined(BUILD_PROFILE_RELEASE)
#error "VBAT_TEST_HOOKS must not be defined in RELEASE builds"
#endif
#include "unity.h"
#include "vbat.h"
#include "vbat_if.h"
#include "vbat_telemetry_if.h"
#include "drv_adc.h"
#include "fake_adc_hw.h"
#include "vbat_bsp_if.h"

void vbat_bsp_stub_set_ready(bool ready);
#include "safety_ctrl.h"
#include "revd_if.h"
#include "osal.h"

static uint32_t s_tick;
uint32_t osal_tick_ms(void) { return s_tick; }
safety_state_t safety_ctrl_get_state(void) { return SAFETY_STATE_SAFE_OFF; }

bool drv_adc_init(void);
void drv_adc_irq_handler(void);
uint32_t drv_adc_vrefint_cal(void);

void setUp(void)
{
    s_tick = 0u;
    fake_adc_reset();
    (void)vbat_init(NULL);
}
void tearDown(void) {}

static void test_init_programs_registers(void)
{
    fake_adc_set(DRV_VREFINT_CAL_ADDR, 0xABCD1234u);
    TEST_ASSERT_TRUE(drv_adc_init());
    TEST_ASSERT_EQUAL_HEX32(0x1234u, drv_adc_vrefint_cal());

    /* WP3-03: WP3 does not touch RCC, GPIO, SYSCFG, ADC3_CCR or NVIC (WP1 BSP owns them). */
    TEST_ASSERT_EQUAL_HEX32(0u, fake_adc_get(DRV_RCC_BASE + DRV_RCC_AHB1ENR_OFFS));
    TEST_ASSERT_EQUAL_HEX32(0u, fake_adc_get(DRV_RCC_BASE + DRV_RCC_AHB4ENR_OFFS));
    TEST_ASSERT_EQUAL_HEX32(0u, fake_adc_get(DRV_SYSCFG_BASE + DRV_SYSCFG_ADC2ALT_OFFS));
    TEST_ASSERT_EQUAL_HEX32(0u, fake_adc_get(DRV_ADC3_BASE + DRV_ADC3_CCR_OFFSET));
    TEST_ASSERT_EQUAL_HEX32(0u, fake_adc_get(DRV_GPIOA_BASE + DRV_GPIO_MODER_OFFS));
    TEST_ASSERT_EQUAL_HEX32(0u, fake_adc_get(DRV_NVIC_ISER0));

    /* ADC1: 12-bit, TIM6 TRGO rising, AWD1 single channel 16. */
    {
        const uint32_t cfgr = fake_adc_get(DRV_ADC1_BASE + DRV_ADC_CFGR_OFFS);
        TEST_ASSERT_EQUAL_HEX32(6u, (cfgr >> 2u) & 7u);
        TEST_ASSERT_EQUAL_HEX32(13u, (cfgr >> 5u) & 0x1Fu);
        TEST_ASSERT_EQUAL_HEX32(1u, (cfgr >> 10u) & 3u);
        TEST_ASSERT_BITS_HIGH(DRV_ADC_CFGR_AWD1EN | DRV_ADC_CFGR_AWD1SGL, cfgr);
        TEST_ASSERT_EQUAL_HEX32(16u, (cfgr >> 26u) & 0x1Fu);
    }
    /* SMP16 = 7 (810.5 cycles), SMP17 on ADC2 = 7. */
    TEST_ASSERT_EQUAL_HEX32(7u, (fake_adc_get(DRV_ADC1_BASE + DRV_ADC_SMPR2_OFFS) >> 18u) & 7u);
    TEST_ASSERT_EQUAL_HEX32(7u, (fake_adc_get(DRV_ADC2_BASE + DRV_ADC_SMPR2_OFFS) >> 21u) & 7u);
    TEST_ASSERT_EQUAL_HEX32(17u, (fake_adc_get(DRV_ADC2_BASE + DRV_ADC_SQR1_OFFS) >> 6u) & 0x1Fu);
#if (KDI1_BOARD_REV_D != 0)
    TEST_ASSERT_EQUAL_HEX32(1u, fake_adc_get(DRV_ADC1_BASE + DRV_ADC_SQR1_OFFS) & 0xFu);
    TEST_ASSERT_EQUAL_HEX32(3u, (fake_adc_get(DRV_ADC1_BASE + DRV_ADC_SQR1_OFFS) >> 12u) & 0x1Fu);
    TEST_ASSERT_EQUAL_HEX32(7u, (fake_adc_get(DRV_ADC1_BASE + DRV_ADC_SMPR1_OFFS) >> 9u) & 7u);
    /* WP3-03: PD5 MODER untouched by WP3. */
    TEST_ASSERT_EQUAL_HEX32(0u, (fake_adc_get(DRV_GPIOD_BASE + DRV_GPIO_MODER_OFFS) >> 10u) & 3u);
#else
    TEST_ASSERT_EQUAL_HEX32(0u, fake_adc_get(DRV_ADC1_BASE + DRV_ADC_SQR1_OFFS) & 0xFu);
#endif
    TEST_ASSERT_EQUAL_HEX32(16u, (fake_adc_get(DRV_ADC1_BASE + DRV_ADC_SQR1_OFFS) >> 6u) & 0x1Fu);

    TEST_ASSERT_EQUAL_UINT32(662u << 4u, fake_adc_get(DRV_ADC1_BASE + DRV_ADC_LTR1_OFFS));
    TEST_ASSERT_EQUAL_UINT32(2649u << 4u, fake_adc_get(DRV_ADC1_BASE + DRV_ADC_HTR1_OFFS));
    TEST_ASSERT_BITS_HIGH(DRV_ADC_IER_EOSIE | DRV_ADC_IER_AWD1IE, fake_adc_get(DRV_ADC1_BASE + DRV_ADC_IER_OFFS));
    TEST_ASSERT_EQUAL_UINT32(1999u, fake_adc_get(DRV_TIM6_BASE + DRV_TIM6_PSC_OFFS));
    TEST_ASSERT_EQUAL_UINT32(1999u, fake_adc_get(DRV_TIM6_BASE + DRV_TIM6_ARR_OFFS));
    TEST_ASSERT_EQUAL_HEX32(2u << 4u, fake_adc_get(DRV_TIM6_BASE + DRV_TIM6_CR2_OFFS));
    TEST_ASSERT_BITS_HIGH(DRV_TIM6_CR1_CEN, fake_adc_get(DRV_TIM6_BASE + DRV_TIM6_CR1_OFFS));
    TEST_ASSERT_EQUAL_HEX32(0u, fake_adc_get(DRV_NVIC_ISER0)); /* NVIC enable is WP1 (WP3-03) */
    TEST_ASSERT_BITS_HIGH(DRV_ADC_CR_ADSTART, fake_adc_get(DRV_ADC1_BASE + DRV_ADC_CR_OFFS));
    TEST_ASSERT_BITS_HIGH(DRV_ADC_CR_ADSTART, fake_adc_get(DRV_ADC2_BASE + DRV_ADC_CR_OFFS));
    TEST_ASSERT_EQUAL_UINT32(3u, (fake_adc_get(DRV_ADC12_COMMON_BASE + DRV_ADC12_CCR_OFFS) >> 16u) & 3u);
    TEST_ASSERT_TRUE(fake_adc_delay_us() >= 20u);
}

static void test_init_timeout(void)
{
    fake_adc_set_cal_stuck(true);
    TEST_ASSERT_FALSE(drv_adc_init());
    /* TIM6 not started on failure. */
    TEST_ASSERT_EQUAL_HEX32(0u, fake_adc_get(DRV_TIM6_BASE + DRV_TIM6_CR1_OFFS));
}

static void test_prestart_not_ready(void)
{
    vbat_bsp_stub_set_ready(false);
    TEST_ASSERT_FALSE(drv_adc_init());
    TEST_ASSERT_EQUAL_HEX32(0u, fake_adc_get(DRV_TIM6_BASE + DRV_TIM6_CR1_OFFS));
    vbat_bsp_stub_set_ready(true);
    TEST_ASSERT_TRUE(drv_adc_init());
}

static void push_scan(uint32_t pa0, uint32_t vref)
{
    fake_adc_push_dr1(pa0);
#if (KDI1_BOARD_REV_D != 0)
    fake_adc_push_dr1(pa0);
#endif
    fake_adc_push_dr2(vref);
    fake_adc_set(DRV_ADC1_BASE + DRV_ADC_ISR_OFFS, DRV_ADC_ISR_EOS);
    fake_adc_set(DRV_ADC2_BASE + DRV_ADC_ISR_OFFS, DRV_ADC_ISR_EOS);
    drv_adc_irq_handler();
}

static void test_ovr_without_eos_does_not_pop(void)
{
    uint32_t mv = 0u, seq = 0u;
    bool valid = true;
    TEST_ASSERT_TRUE(drv_adc_init());
    fake_adc_set(DRV_VREFINT_CAL_ADDR, 1500u);
    /* OVR without EOS: no sequence completed, DR must not be popped. */
    fake_adc_push_dr1(1500u);
    fake_adc_set(DRV_ADC1_BASE + DRV_ADC_ISR_OFFS, DRV_ADC_ISR_OVR);
    fake_adc_set(DRV_ADC2_BASE + DRV_ADC_ISR_OFFS, DRV_ADC_ISR_EOS);
    drv_adc_irq_handler();
    TEST_ASSERT_FALSE(vbat_if_get_mv(&mv, &seq, &valid));
    /* Next good sequence still reads the queued PA0 value (not popped early). */
    push_scan(1500u, 1500u);
    push_scan(1500u, 1500u);
    push_scan(1500u, 1500u);
    TEST_ASSERT_TRUE(vbat_if_get_mv(&mv, &seq, &valid));
    TEST_ASSERT_UINT32_WITHIN(40u, 24913u, mv);
}

static void test_eos_irq_feeds_samples(void)
{
    uint32_t mv = 0u, seq = 0u;
    bool valid = false;
    uint32_t i;
    fake_adc_set(DRV_VREFINT_CAL_ADDR, 1500u);
    TEST_ASSERT_TRUE(drv_adc_init());
    for (i = 0u; i < 3u; i++) {
        s_tick += 20u;
        push_scan(1500u, 1500u);
    }
    TEST_ASSERT_TRUE(vbat_if_get_mv(&mv, &seq, &valid));
    TEST_ASSERT_TRUE(valid);
    TEST_ASSERT_EQUAL_UINT32(1u, seq);
    TEST_ASSERT_UINT32_WITHIN(40u, 24913u, mv);
    /* EOS flag cleared (rc_w1). */
    TEST_ASSERT_EQUAL_HEX32(0u, fake_adc_get(DRV_ADC1_BASE + DRV_ADC_ISR_OFFS) & DRV_ADC_ISR_EOS);
}

static void test_adc2_not_done_marks_invalid(void)
{
    uint32_t mv = 0u, seq = 0u;
    bool valid = true;
    fake_adc_set(DRV_VREFINT_CAL_ADDR, 1500u);
    TEST_ASSERT_TRUE(drv_adc_init());
    fake_adc_push_dr1(1500u);
#if (KDI1_BOARD_REV_D != 0)
    fake_adc_push_dr1(1500u);
#endif
    fake_adc_set(DRV_ADC1_BASE + DRV_ADC_ISR_OFFS, DRV_ADC_ISR_EOS);
    fake_adc_set(DRV_ADC2_BASE + DRV_ADC_ISR_OFFS, 0u);
    drv_adc_irq_handler();
    TEST_ASSERT_FALSE(vbat_if_get_mv(&mv, &seq, &valid));
    TEST_ASSERT_FALSE(valid);
}

static void test_overrun_marks_invalid(void)
{
    uint32_t mv = 0u, seq = 0u;
    bool valid = true;
    TEST_ASSERT_TRUE(drv_adc_init());
    fake_adc_push_dr1(1500u);
#if (KDI1_BOARD_REV_D != 0)
    fake_adc_push_dr1(1500u);
#endif
    fake_adc_push_dr2(1500u);
    fake_adc_set(DRV_ADC1_BASE + DRV_ADC_ISR_OFFS, DRV_ADC_ISR_OVR);
    fake_adc_set(DRV_ADC2_BASE + DRV_ADC_ISR_OFFS, DRV_ADC_ISR_EOS);
    drv_adc_irq_handler();
    TEST_ASSERT_FALSE(vbat_if_get_mv(&mv, &seq, &valid));
}

static void test_awd_irq_sticky(void)
{
    vbat_telemetry_snapshot_t t;
    TEST_ASSERT_TRUE(drv_adc_init());
    fake_adc_set(DRV_ADC1_BASE + DRV_ADC_ISR_OFFS, DRV_ADC_ISR_AWD1);
    drv_adc_irq_handler();
    fake_adc_set(DRV_ADC1_BASE + DRV_ADC_ISR_OFFS, DRV_ADC_ISR_AWD1);
    drv_adc_irq_handler();
    /* IRQ with no flags: nothing counted. */
    drv_adc_irq_handler();
    fake_adc_set(DRV_VREFINT_CAL_ADDR, 1500u);
    push_scan(1500u, 1500u);
    s_tick = 20u;
    TEST_ASSERT_EQUAL(VBAT_TEL_OK, vbat_telemetry_get(&t));
    TEST_ASSERT_EQUAL_UINT32(2u, t.awd_event_count);
}

#if (KDI1_BOARD_REV_D != 0)
static void test_revd_pd5_read(void)
{
    bool active = false;
    TEST_ASSERT_TRUE(drv_adc_init());
    fake_adc_set(DRV_VREFINT_CAL_ADDR, 1500u);
    fake_adc_set(DRV_GPIOD_BASE + DRV_GPIO_IDR_OFFS, 1uL << 5u);
    push_scan(1500u, 1500u);
    TEST_ASSERT_TRUE(ov_fault_if_active(&active));
    TEST_ASSERT_TRUE(active);
    fake_adc_set(DRV_GPIOD_BASE + DRV_GPIO_IDR_OFFS, 0u);
    push_scan(1500u, 1500u);
    TEST_ASSERT_TRUE(ov_fault_if_active(&active));
    TEST_ASSERT_FALSE(active);
}
#endif

static void test_adc2_eos_arrives_during_wait(void)
{
    uint32_t mv = 0u, seq = 0u;
    bool valid = false;
    uint32_t i;
    fake_adc_set(DRV_VREFINT_CAL_ADDR, 1500u);
    TEST_ASSERT_TRUE(drv_adc_init());
    /* WP3-07: ADC2 EOS is late on the first ISR read, then set on the next read. */
    for (i = 0u; i < 3u; i++) {
        fake_adc_push_dr1(1500u);
#if (KDI1_BOARD_REV_D != 0)
        fake_adc_push_dr1(1500u);
#endif
        fake_adc_push_dr2(1500u);
        fake_adc_set(DRV_ADC1_BASE + DRV_ADC_ISR_OFFS, DRV_ADC_ISR_EOS);
        fake_adc_set(DRV_ADC2_BASE + DRV_ADC_ISR_OFFS, 0u);
        fake_adc_set_adc2_eos_after(2u);
        drv_adc_irq_handler();
        fake_adc_set_adc2_eos_after(0u);
    }
    TEST_ASSERT_TRUE(vbat_if_get_mv(&mv, &seq, &valid));
    TEST_ASSERT_TRUE(valid);
    TEST_ASSERT_UINT32_WITHIN(40u, 24913u, mv);
}

/* WP3-D-01: drive three scans where ADC2 EOS is absent on the handler's first ADC2 ISR read
 * and appears on ADC2 ISR read number eos_after (0 = never). Returns whether the median is valid. */
static bool late_eos_scans_valid(uint32_t eos_after)
{
    uint32_t mv = 0u, seq = 0u;
    bool valid = false;
    uint32_t i;
    fake_adc_set(DRV_VREFINT_CAL_ADDR, 1500u);
    TEST_ASSERT_TRUE(drv_adc_init());
    for (i = 0u; i < 3u; i++) {
        fake_adc_push_dr1(1500u);
#if (KDI1_BOARD_REV_D != 0)
        fake_adc_push_dr1(1500u);
#endif
        fake_adc_push_dr2(1500u);
        fake_adc_set(DRV_ADC1_BASE + DRV_ADC_ISR_OFFS, DRV_ADC_ISR_EOS);
        fake_adc_set(DRV_ADC2_BASE + DRV_ADC_ISR_OFFS, 0u);
        fake_adc_set_adc2_eos_after(eos_after);
        drv_adc_irq_handler();
        fake_adc_set_adc2_eos_after(0u);
    }
    (void)vbat_if_get_mv(&mv, &seq, &valid);
    return valid;
}

/* Reads: 1 before the wait loop, then one per loop iteration, so the last read inside the
 * loop is read number DRV_ADC2_EOS_WAIT_LIMIT + 1. The read numbers below are literals, not
 * expressions of the macro, so a change of the bound itself is detected. */
static void test_adc2_eos_wait_limit_value(void)
{
    TEST_ASSERT_EQUAL_UINT32(2000u, DRV_ADC2_EOS_WAIT_LIMIT);
}
static void test_adc2_eos_at_wait_limit_minus_one_accepted(void)
{
    TEST_ASSERT_TRUE(late_eos_scans_valid(1999u));
}

static void test_adc2_eos_on_last_wait_read_accepted(void)
{
    TEST_ASSERT_TRUE(late_eos_scans_valid(2001u));
}

static void test_adc2_eos_one_read_past_wait_rejected(void)
{
    /* One read after the bound: the scan is marked invalid (design_note: ADC2 EOS not set -> scan invalid). */
    TEST_ASSERT_FALSE(late_eos_scans_valid(2002u));
}

static void test_adc2_eos_never_arrives_rejected(void)
{
    /* EOS never set: the bounded loop ends and the scan is marked invalid (design_note B-section:
     * "reads ADC2 DR for VREFINT when ADC2 EOS is set, otherwise marks the scan invalid"). */
    TEST_ASSERT_FALSE(late_eos_scans_valid(0u));
}

/* WP3-L-02: ADC1 calibration poll (src/drv_adc_run.c poll_bits, DRV_ADC_POLL_LIMIT).
 * The fake clears ADC1 ADCAL on poll read number N. Reads are literal counts. */
static bool init_with_cal_done_on_read(uint32_t reads)
{
    fake_adc_set_cal_done_after(reads);
    return drv_adc_init();
}

static void test_poll_limit_value(void)
{
    TEST_ASSERT_EQUAL_UINT32(1000000u, DRV_ADC_POLL_LIMIT);
}

static void test_poll_ready_at_limit_minus_one_succeeds(void)
{
    TEST_ASSERT_TRUE(init_with_cal_done_on_read(999999u));
    TEST_ASSERT_TRUE((fake_adc_get(DRV_TIM6_BASE + DRV_TIM6_CR1_OFFS) & DRV_TIM6_CR1_CEN) != 0u);
}

static void test_poll_ready_at_limit_succeeds(void)
{
    TEST_ASSERT_TRUE(init_with_cal_done_on_read(1000000u));
    TEST_ASSERT_TRUE((fake_adc_get(DRV_TIM6_BASE + DRV_TIM6_CR1_OFFS) & DRV_TIM6_CR1_CEN) != 0u);
}

static void test_poll_ready_after_limit_fails(void)
{
    TEST_ASSERT_FALSE(init_with_cal_done_on_read(1000001u));
    TEST_ASSERT_EQUAL_HEX32(0u, fake_adc_get(DRV_TIM6_BASE + DRV_TIM6_CR1_OFFS));
}

static void test_poll_never_ready_fails(void)
{
    fake_adc_set_cal_stuck(true);
    TEST_ASSERT_FALSE(drv_adc_init());
    TEST_ASSERT_EQUAL_HEX32(0u, fake_adc_get(DRV_TIM6_BASE + DRV_TIM6_CR1_OFFS));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_init_programs_registers);
    RUN_TEST(test_init_timeout);
    RUN_TEST(test_poll_limit_value);
    RUN_TEST(test_poll_ready_at_limit_minus_one_succeeds);
    RUN_TEST(test_poll_ready_at_limit_succeeds);
    RUN_TEST(test_poll_ready_after_limit_fails);
    RUN_TEST(test_poll_never_ready_fails);
    RUN_TEST(test_prestart_not_ready);
    RUN_TEST(test_ovr_without_eos_does_not_pop);
    RUN_TEST(test_eos_irq_feeds_samples);
    RUN_TEST(test_adc2_not_done_marks_invalid);
    RUN_TEST(test_overrun_marks_invalid);
    RUN_TEST(test_awd_irq_sticky);
    RUN_TEST(test_adc2_eos_arrives_during_wait);
    RUN_TEST(test_adc2_eos_wait_limit_value);
    RUN_TEST(test_adc2_eos_at_wait_limit_minus_one_accepted);
    RUN_TEST(test_adc2_eos_on_last_wait_read_accepted);
    RUN_TEST(test_adc2_eos_one_read_past_wait_rejected);
    RUN_TEST(test_adc2_eos_never_arrives_rejected);
#if (KDI1_BOARD_REV_D != 0)
    RUN_TEST(test_revd_pd5_read);
#endif
    return UNITY_END();
}
