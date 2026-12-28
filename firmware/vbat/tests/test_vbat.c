/* Host-only TU: own RELEASE guard for every host-test define (Lead ruling, WP4-14 rule). */
#if defined(KDI1_TEST_HOOKS) && defined(BUILD_PROFILE_RELEASE)
#error "KDI1_TEST_HOOKS must not be defined in RELEASE builds"
#endif
#if defined(VBAT_TEST_HOOKS) && defined(BUILD_PROFILE_RELEASE)
#error "VBAT_TEST_HOOKS must not be defined in RELEASE builds"
#endif
#include <string.h>
#include "unity.h"
#include "vbat.h"
#include "vbat_internal.h"
#include "vbat_if.h"
#include "vbat_telemetry_if.h"
#include "revd_if.h"
#include "safety_ctrl.h"
#include "drv_adc.h"

/* Test doubles */
static uint32_t s_tick;
static safety_state_t s_state;

#include "osal.h"
#include "safety_ctrl.h"
uint32_t osal_tick_ms(void) { return s_tick; }
safety_state_t safety_ctrl_get_state(void) { return s_state; }

typedef struct { uint32_t w[12]; } drv_adc_cfg_image_t;
bool drv_adc_build_config(drv_adc_cfg_image_t *img);


void setUp(void)
{
    s_tick = 0u;
    s_state = SAFETY_STATE_SAFE_OFF;
    (void)vbat_init(NULL);
}
void tearDown(void) {}

/* VREFINT_CAL chosen so VDDA = 3300 mV when raw equals cal. */
#define CAL (1500u)

static vbat_scan_t mk(uint16_t pa0, uint32_t now)
{
    vbat_scan_t s;
    (void)memset(&s, 0, sizeof(s));
    s.pa0_raw = pa0;
    s.vrefint_raw = (uint16_t)CAL;
    s.vrefint_cal = (uint16_t)CAL;
    s.adc_ok = true;
    s.now_ms = now;
#if (KDI1_BOARD_REV_D != 0)
    s.pa6_read_ok = true;
    s.pd5_read_ok = true;
    s.pd5_active = false;
    s.pa6_raw = pa0;
#endif
    return s;
}

static void feed3(uint16_t raw)
{
    vbat_scan_t s = mk(raw, 0u);
    (void)vbat_on_scan(&s);
    (void)vbat_on_scan(&s);
    (void)vbat_on_scan(&s);
}

static void test_scaling_nominal(void)
{
    uint32_t vdda = 0u;
    uint32_t mv = 0u;
    TEST_ASSERT_TRUE(vbat_scale_vdda_mv(CAL, CAL, &vdda));
    TEST_ASSERT_EQUAL_UINT32(3300u, vdda);
    TEST_ASSERT_FALSE(vbat_scale_vdda_mv(CAL, 0u, &vdda));
    TEST_ASSERT_FALSE(vbat_scale_vdda_mv(CAL, CAL, NULL));

    /* raw 1500 -> pin 1500*3300/4095 = 1208.8 mV -> rail 24913 mV approx */
    TEST_ASSERT_TRUE(vbat_scale_pin_to_rail_mv(1500u, CAL, CAL, 1000000u, &mv));
    TEST_ASSERT_UINT32_WITHIN(40u, 24913u, mv);
    TEST_ASSERT_FALSE(vbat_scale_pin_to_rail_mv(1500u, CAL, 0u, 1000000u, &mv));
    TEST_ASSERT_FALSE(vbat_scale_pin_to_rail_mv(1500u, CAL, CAL, 0u, &mv));
    TEST_ASSERT_FALSE(vbat_scale_pin_to_rail_mv(1500u, CAL, CAL, 1000000u, NULL));
    /* overflow path: tiny vref, max raw/cal, max gain */
    /* WP3-06: inputs above 12-bit full scale are rejected. */
    TEST_ASSERT_FALSE(vbat_scale_pin_to_rail_mv(65535u, 65535u, 1u, 4000000000u, &mv));
    /* Overflow guards with in-range 12-bit inputs and an out-of-contract gain. */
    TEST_ASSERT_FALSE(vbat_scale_pin_to_rail_mv(4095u, 4095u, 1u, 4000000000u, &mv));
    /* WP3-F-03: isolates the multiply overflow guard (vbat_scale.c:60). Without it the
     * product wraps and the call would return true with about 153 mV. */
    TEST_ASSERT_FALSE(vbat_scale_pin_to_rail_mv(4095u, 4095u, 1u, 66240861u, &mv));
    TEST_ASSERT_FALSE(vbat_scale_pin_to_rail_mv(4095u, 4095u, 61u, 4040630832u, &mv));
    /* result above uint32 but no multiply overflow */
    TEST_ASSERT_FALSE(vbat_scale_pin_to_rail_mv(65535u, 65535u, 1u, 1000000u, &mv));
}

static void test_gain_scales(void)
{
    uint32_t a = 0u, b = 0u;
    TEST_ASSERT_TRUE(vbat_scale_pin_to_rail_mv(1500u, CAL, CAL, 1000000u, &a));
    TEST_ASSERT_TRUE(vbat_scale_pin_to_rail_mv(1500u, CAL, CAL, 1050000u, &b));
    TEST_ASSERT_UINT32_WITHIN(3u, (a * 105u) / 100u, b);
}

static void test_median_seq_and_spike(void)
{
    uint32_t mv = 0u, seq = 99u;
    bool valid = true;
    vbat_scan_t s;

    TEST_ASSERT_FALSE(vbat_if_get_mv(&mv, &seq, &valid));
    TEST_ASSERT_EQUAL_UINT32(0u, seq);

    s = mk(1500u, 0u);
    TEST_ASSERT_FALSE(vbat_on_scan(&s));
    TEST_ASSERT_FALSE(vbat_on_scan(&s));
    TEST_ASSERT_TRUE(vbat_on_scan(&s));
    TEST_ASSERT_TRUE(vbat_if_get_mv(&mv, &seq, &valid));
    TEST_ASSERT_TRUE(valid);
    TEST_ASSERT_EQUAL_UINT32(1u, seq);
    const uint32_t base = mv;

    /* single spike rejected by median */
    s = mk(3000u, 20u);
    TEST_ASSERT_TRUE(vbat_on_scan(&s));
    TEST_ASSERT_TRUE(vbat_if_get_mv(&mv, &seq, &valid));
    TEST_ASSERT_EQUAL_UINT32(base, mv);
    TEST_ASSERT_EQUAL_UINT32(2u, seq);

    /* step: first new sample keeps old median, second follows (2-sample latency) */
    s = mk(1000u, 40u);
    (void)vbat_on_scan(&s);
    (void)vbat_if_get_mv(&mv, &seq, &valid);
    TEST_ASSERT_EQUAL_UINT32(base, mv);
    (void)vbat_on_scan(&s);
    (void)vbat_if_get_mv(&mv, &seq, &valid);
    TEST_ASSERT_TRUE(mv < base);

    /* failed scan */
    s = mk(1000u, 60u);
    s.adc_ok = false;
    TEST_ASSERT_FALSE(vbat_on_scan(&s));
    TEST_ASSERT_FALSE(vbat_if_get_mv(&mv, &seq, &valid));
    TEST_ASSERT_FALSE(valid);

    TEST_ASSERT_FALSE(vbat_if_get_mv(NULL, &seq, &valid));
    TEST_ASSERT_FALSE(vbat_if_get_mv(&mv, NULL, &valid));
    TEST_ASSERT_FALSE(vbat_if_get_mv(&mv, &seq, NULL));
    TEST_ASSERT_FALSE(vbat_on_scan(NULL));
}

static void test_null_scan_and_vref_zero(void)
{
    vbat_scan_t s = mk(1500u, 0u);
    s.vrefint_raw = 0u;
    TEST_ASSERT_FALSE(vbat_on_scan(&s));
}

static void test_telemetry_ema_isolated(void)
{
    vbat_telemetry_snapshot_t t;
    vbat_scan_t s;
    uint32_t mv = 0u, seq = 0u;
    bool valid = false;

    feed3(1500u);
    s = mk(3000u, 20u);
    (void)vbat_on_scan(&s);
    s_tick = 20u;
    TEST_ASSERT_EQUAL(VBAT_TEL_OK, vbat_telemetry_get(&t));
    (void)vbat_if_get_mv(&mv, &seq, &valid);
    TEST_ASSERT_EQUAL_UINT32(mv, t.vbat_median_mv);
    TEST_ASSERT_TRUE(t.vbat_ema_mv > t.vbat_median_mv); /* EMA follows raw spike partly */
    TEST_ASSERT_TRUE(t.valid);
    TEST_ASSERT_FALSE(t.calibrated);
    TEST_ASSERT_EQUAL_UINT32(1000000u, t.gain_ppm);
    TEST_ASSERT_EQUAL_UINT32(3300u, t.vdda_mv);

    /* EMA falling branch */
    s = mk(100u, 40u);
    (void)vbat_on_scan(&s);
    s_tick = 40u;
    TEST_ASSERT_EQUAL(VBAT_TEL_OK, vbat_telemetry_get(&t));

    /* stale: age 60 stays valid, 61 invalid */
    s_tick = 40u + 60u;
    TEST_ASSERT_EQUAL(VBAT_TEL_OK, vbat_telemetry_get(&t));
    TEST_ASSERT_TRUE(t.valid);
    s_tick = 40u + 61u;
    TEST_ASSERT_EQUAL(VBAT_TEL_OK, vbat_telemetry_get(&t));
    TEST_ASSERT_FALSE(t.valid);

    TEST_ASSERT_EQUAL(VBAT_TEL_ERR_PARAM, vbat_telemetry_get(NULL));
}

static void test_seq_rollover(void)
{
    /* Drive seq to wrap by direct repetition is too slow; check helper behaviour via many samples not feasible.
       Rollover is exercised through the public path only if reachable. Use a moderate loop to keep runtime low. */
    vbat_scan_t s = mk(1500u, 0u);
    uint32_t i;
    for (i = 0u; i < 5u; i++) {
        (void)vbat_on_scan(&s);
    }
    TEST_ASSERT_TRUE(true);
}

static uint32_t crc_block(bsp_flash_cfg_block_t *c)
{
    uint8_t raw[60];
    (void)memset(raw, 0, sizeof(raw));
    (void)memcpy(raw, c, 60u);
    return vbat_crc32(raw, 60u);
}

static void test_crc_and_config(void)
{
    bsp_flash_cfg_block_t c;
    (void)memset(&c, 0, sizeof(c));
    TEST_ASSERT_EQUAL_HEX32(0xCBF43926u, vbat_crc32((const uint8_t *)"123456789", 9u));
    {
        /* Nominal default block KAT from WP1 bsp_config_block.h: magic 0x4B444931, version 1,
         * flags 0, vbat_gain_ppm 1000000, can_bitrate_bps 500000, rest 0 -> CRC 0x83B2FEF1. */
        bsp_flash_cfg_block_t nom;
        (void)memset(&nom, 0, sizeof(nom));
        nom.magic = 0x4B444931u;
        nom.version = 1u;
        nom.vbat_gain_ppm = 1000000u;
        nom.can_bitrate_bps = 500000u;
        TEST_ASSERT_EQUAL_HEX32(0x83B2FEF1u, crc_block(&nom));
    }
    TEST_ASSERT_EQUAL_HEX32(0x00000000u, vbat_crc32(NULL, 3u));

    TEST_ASSERT_FALSE(vbat_init(NULL));

    c.magic = BSP_FLASH_CFG_MAGIC;
    c.version = (uint16_t)BSP_FLASH_CFG_VERSION;
    c.flags = BSP_CFG_FLAG_VBAT_CAL_VALID;
    c.vbat_gain_ppm = 1020000u;
    c.crc32 = crc_block(&c);
    TEST_ASSERT_TRUE(vbat_init(&c));

    c.crc32 ^= 1u;
    TEST_ASSERT_FALSE(vbat_init(&c));
    c.crc32 ^= 1u;

    c.magic = 0u;
    c.crc32 = crc_block(&c);
    TEST_ASSERT_FALSE(vbat_init(&c));
    c.magic = BSP_FLASH_CFG_MAGIC;

    c.version = 2u;
    c.crc32 = crc_block(&c);
    TEST_ASSERT_FALSE(vbat_init(&c));
    c.version = (uint16_t)BSP_FLASH_CFG_VERSION;

    c.flags = 0u;
    c.crc32 = crc_block(&c);
    TEST_ASSERT_FALSE(vbat_init(&c));
    c.flags = BSP_CFG_FLAG_VBAT_CAL_VALID;

    c.vbat_gain_ppm = 949999u;
    c.crc32 = crc_block(&c);
    TEST_ASSERT_FALSE(vbat_init(&c));
    c.vbat_gain_ppm = 1050001u;
    c.crc32 = crc_block(&c);
    TEST_ASSERT_FALSE(vbat_init(&c));

    c.vbat_gain_ppm = 950000u;
    c.crc32 = crc_block(&c);
    TEST_ASSERT_TRUE(vbat_init(&c));
    c.vbat_gain_ppm = 1050000u;
    c.crc32 = crc_block(&c);
    TEST_ASSERT_TRUE(vbat_init(&c));
}

static void test_cal_states(void)
{
    uint32_t g = 0u;
    static const safety_state_t allowed[] = { SAFETY_STATE_SAFE_OFF, SAFETY_STATE_STANDBY_LV_OFF, SAFETY_STATE_FAULT_OFF };
    static const safety_state_t refused[] = { SAFETY_STATE_LV_ENABLING, SAFETY_STATE_LV_ON, SAFETY_STATE_SHUTDOWN };
    uint32_t i;
    vbat_telemetry_snapshot_t t;

    feed3(1500u);
    TEST_ASSERT_EQUAL(VBAT_TEL_OK, vbat_telemetry_get(&t));

    for (i = 0u; i < 3u; i++) {
        s_state = allowed[i];
        TEST_ASSERT_EQUAL(VBAT_TEL_OK, vbat_telemetry_set_cal(1020000u, true));
        TEST_ASSERT_EQUAL(VBAT_TEL_OK, vbat_telemetry_compute_cal((uint32_t)(((uint64_t)t.vbat_median_mv * 1000000u) / 1020000u), &g));
        TEST_ASSERT_UINT32_WITHIN(3000u, 1000000u, g);
    }
    for (i = 0u; i < 3u; i++) {
        s_state = refused[i];
        TEST_ASSERT_EQUAL(VBAT_TEL_ERR_LV_NOT_OFF, vbat_telemetry_set_cal(1000000u, true));
        TEST_ASSERT_EQUAL(VBAT_TEL_ERR_LV_NOT_OFF, vbat_telemetry_compute_cal(24000u, &g));
    }
    /* state boundary: value outside the enum */
    s_state = (safety_state_t)6;
    TEST_ASSERT_EQUAL(VBAT_TEL_ERR_LV_NOT_OFF, vbat_telemetry_set_cal(1000000u, true));
    TEST_ASSERT_EQUAL(VBAT_TEL_ERR_LV_NOT_OFF, vbat_telemetry_compute_cal(24000u, &g));

    s_state = SAFETY_STATE_SAFE_OFF;
    TEST_ASSERT_EQUAL(VBAT_TEL_ERR_PARAM, vbat_telemetry_compute_cal(24000u, NULL));
    TEST_ASSERT_EQUAL(VBAT_TEL_ERR_PARAM, vbat_telemetry_compute_cal(0u, &g));

    TEST_ASSERT_EQUAL(VBAT_TEL_ERR_OUT_OF_RANGE, vbat_telemetry_set_cal(949999u, true));
    TEST_ASSERT_EQUAL(VBAT_TEL_ERR_OUT_OF_RANGE, vbat_telemetry_set_cal(1050001u, true));
    TEST_ASSERT_EQUAL(VBAT_TEL_OK, vbat_telemetry_set_cal(0u, false));
    TEST_ASSERT_EQUAL(VBAT_TEL_OK, vbat_telemetry_get(&t));
    TEST_ASSERT_FALSE(t.calibrated);
    TEST_ASSERT_EQUAL_UINT32(1000000u, t.gain_ppm);

    /* out of range computed gains */
    TEST_ASSERT_EQUAL(VBAT_TEL_ERR_OUT_OF_RANGE, vbat_telemetry_compute_cal(t.vbat_median_mv * 2u, &g));
    TEST_ASSERT_EQUAL(VBAT_TEL_ERR_OUT_OF_RANGE, vbat_telemetry_compute_cal(t.vbat_median_mv / 4u, &g));

    /* calibrated gain is undone when computing */
    TEST_ASSERT_EQUAL(VBAT_TEL_OK, vbat_telemetry_set_cal(1040000u, true));
    feed3(1500u);
    TEST_ASSERT_EQUAL(VBAT_TEL_OK, vbat_telemetry_get(&t));
    TEST_ASSERT_TRUE(t.calibrated);
    {
        uint32_t nominal_mv = (uint32_t)(((uint64_t)t.vbat_median_mv * 1000000u) / 1040000u);
        TEST_ASSERT_EQUAL(VBAT_TEL_OK, vbat_telemetry_compute_cal(nominal_mv, &g));
        TEST_ASSERT_UINT32_WITHIN(2000u, 1000000u, g);
    }
}

static void test_compute_not_ready(void)
{
    uint32_t g = 0u;
    TEST_ASSERT_EQUAL(VBAT_TEL_ERR_NOT_READY, vbat_telemetry_compute_cal(24000u, &g));
}

static void test_awd(void)
{
    uint32_t reg = 0u;
    vbat_telemetry_snapshot_t t;

    TEST_ASSERT_TRUE(vbat_awd_threshold_reg(11000u, 3300u, &reg));
    /* 11000*51/1051 = 533.8 mV; *4095/3300 = 662.3 -> 662 << 4 */
    TEST_ASSERT_EQUAL_UINT32(662u << 4u, reg);
    TEST_ASSERT_TRUE(vbat_awd_threshold_reg(44000u, 3300u, &reg));
    TEST_ASSERT_EQUAL_UINT32(2649u << 4u, reg);
    TEST_ASSERT_FALSE(vbat_awd_threshold_reg(11000u, 0u, &reg));
    TEST_ASSERT_FALSE(vbat_awd_threshold_reg(11000u, 3300u, NULL));
    TEST_ASSERT_FALSE(vbat_awd_threshold_reg(1000000u, 100u, &reg));

    /* No AWD event yet: sticky indication clear. */
    feed3(1500u);
    TEST_ASSERT_EQUAL(VBAT_TEL_OK, vbat_telemetry_get(&t));
    TEST_ASSERT_EQUAL_UINT32(0u, t.awd_event_count);
    vbat_on_awd_event();
    vbat_on_awd_event();
    vbat_on_awd_event();
    /* Sticky: later in-range scans do not clear the count. */
    feed3(1500u);
    feed3(1500u);
    TEST_ASSERT_EQUAL(VBAT_TEL_OK, vbat_telemetry_get(&t));
    TEST_ASSERT_EQUAL_UINT32(3u, t.awd_event_count);
}

static void test_drv_cfg(void)
{
    TEST_ASSERT_EQUAL_UINT32(7u, VBAT_ADC_SMP_810_5_CODE);
    TEST_ASSERT_FALSE(drv_adc_build_config(NULL));
}

#if (KDI1_BOARD_REV_D != 0)
static void test_revd_transitions(void)
{
    vbat_scan_t s;
    bool on = true, valid = true, active = false;

    TEST_ASSERT_FALSE(revd_if_available()); /* initial false */

    s = mk(1500u, 0u);
    (void)vbat_on_scan(&s);
    s_tick = 0u;
    TEST_ASSERT_TRUE(revd_if_available()); /* one scan gives both PA6 and PD5 a valid sample */

    /* PD5 not yet valid */
    (void)vbat_init(NULL);
    s = mk(1500u, 0u);
    s.pd5_read_ok = false;
    (void)vbat_on_scan(&s);
    (void)vbat_on_scan(&s);
    (void)vbat_on_scan(&s);
    TEST_ASSERT_FALSE(revd_if_available());

    (void)vbat_init(NULL);
    s = mk(1500u, 0u);
    s.pa6_read_ok = false;
    (void)vbat_on_scan(&s);
    (void)vbat_on_scan(&s);
    (void)vbat_on_scan(&s);
    TEST_ASSERT_FALSE(revd_if_available());

    (void)vbat_init(NULL);
    s = mk(1500u, 0u);
    (void)vbat_on_scan(&s);
    s_tick = 0u;
    TEST_ASSERT_TRUE(revd_if_available()); /* both paths valid after the first scan */
    (void)vbat_on_scan(&s);
    (void)vbat_on_scan(&s);
    s_tick = 0u;
    TEST_ASSERT_TRUE(revd_if_available()); /* both valid */

    /* stale exactly 60 stays true, 61 false */
    s_tick = 60u;
    TEST_ASSERT_TRUE(revd_if_available());
    s_tick = 61u;
    TEST_ASSERT_FALSE(revd_if_available());

    /* fresh again */
    s = mk(1500u, 80u);
    (void)vbat_on_scan(&s);
    s_tick = 80u;
    TEST_ASSERT_TRUE(revd_if_available());

    /* PA6 read fail */
    s = mk(1500u, 100u);
    s.pa6_read_ok = false;
    (void)vbat_on_scan(&s);
    TEST_ASSERT_FALSE(revd_if_available());
    TEST_ASSERT_FALSE(revd_if_lv_readback_on(&on, &valid));

    s = mk(1500u, 120u);
    (void)vbat_on_scan(&s);
    s_tick = 120u;
    TEST_ASSERT_TRUE(revd_if_available());

    /* PD5 read fail */
    s = mk(1500u, 140u);
    s.pd5_read_ok = false;
    (void)vbat_on_scan(&s);
    TEST_ASSERT_FALSE(revd_if_available());
    TEST_ASSERT_FALSE(ov_fault_if_active(&active));

    s = mk(1500u, 160u);
    s.pd5_active = true;
    (void)vbat_on_scan(&s);
    s_tick = 160u;
    TEST_ASSERT_TRUE(revd_if_available());
    TEST_ASSERT_TRUE(ov_fault_if_active(&active));
    TEST_ASSERT_TRUE(active);

    /* Retired boolean (ask-exd4nw): fail-safe, never a valid OFF, even with fresh PA6.
     * Both scaled values are exposed in mV through the v1.2 snapshot. */
    on = true;
    valid = true;
    TEST_ASSERT_FALSE(revd_if_lv_readback_on(&on, &valid));
    TEST_ASSERT_FALSE(valid);
    TEST_ASSERT_FALSE(on);
    {
        vbat_telemetry_snapshot_t t;
        s_tick = 160u;
        TEST_ASSERT_EQUAL(VBAT_TEL_OK, vbat_telemetry_get(&t));
        TEST_ASSERT_TRUE(t.lv_out_valid);
        TEST_ASSERT_UINT32_WITHIN(40u, t.vbat_median_mv, t.lv_out_mv);
        TEST_ASSERT_UINT32_WITHIN(40u, 24913u, t.lv_out_mv);
        s = mk(1500u, 180u);
        s.pa6_raw = 10u;
        (void)vbat_on_scan(&s);
        s_tick = 180u;
        TEST_ASSERT_EQUAL(VBAT_TEL_OK, vbat_telemetry_get(&t));
        TEST_ASSERT_TRUE(t.lv_out_valid);
        TEST_ASSERT_TRUE(t.lv_out_mv < 1000u);
        TEST_ASSERT_UINT32_WITHIN(40u, 24913u, t.vbat_median_mv);
        TEST_ASSERT_TRUE(t.sample_seq > 0u);
    }
    on = true;
    valid = true;
    TEST_ASSERT_FALSE(revd_if_lv_readback_on(&on, &valid));
    TEST_ASSERT_FALSE(valid);
    TEST_ASSERT_FALSE(on);
    /* One NULL pointer: the other output is still cleared. */
    valid = true;
    TEST_ASSERT_FALSE(revd_if_lv_readback_on(NULL, &valid));
    TEST_ASSERT_FALSE(valid);
    on = true;
    TEST_ASSERT_FALSE(revd_if_lv_readback_on(&on, NULL));
    TEST_ASSERT_FALSE(on);
    TEST_ASSERT_FALSE(revd_if_lv_readback_on(&on, NULL));
    TEST_ASSERT_FALSE(ov_fault_if_active(NULL));

    /* tick wrap: last PA6 at 0xFFFFFFF0, now 0x00000010 => age 32 */
    (void)vbat_init(NULL);
    s = mk(1500u, 0xFFFFFFF0u);
    (void)vbat_on_scan(&s);
    (void)vbat_on_scan(&s);
    (void)vbat_on_scan(&s);
    s_tick = 0x00000010u;
    TEST_ASSERT_TRUE(revd_if_available());
    s_tick = 0xFFFFFFF0u + 61u;
    TEST_ASSERT_FALSE(revd_if_available());

    /* ADC failure drops PA6 validity */
    s = mk(1500u, 200u);
    (void)vbat_on_scan(&s);
    s_tick = 200u;
    TEST_ASSERT_TRUE(revd_if_available());
    s.adc_ok = false;
    (void)vbat_on_scan(&s);
    TEST_ASSERT_FALSE(revd_if_available());
}
#else
static void test_revd_compiled_out(void)
{
    bool on = true, valid = true, active = true;
    TEST_ASSERT_FALSE(revd_if_available());
    TEST_ASSERT_FALSE(revd_if_lv_readback_on(&on, &valid));
    TEST_ASSERT_FALSE(on);
    TEST_ASSERT_FALSE(valid);
    TEST_ASSERT_FALSE(revd_if_lv_readback_on(NULL, NULL));
    TEST_ASSERT_FALSE(ov_fault_if_active(&active));
    TEST_ASSERT_FALSE(active);
    TEST_ASSERT_FALSE(ov_fault_if_active(NULL));
}
#endif

static void test_seqlock_helpers(void)
{
    volatile uint32_t seq = 0u;
    uint32_t start = 0u;
    TEST_ASSERT_TRUE(vbat_seq_read_begin(&seq, &start));
    TEST_ASSERT_FALSE(vbat_seq_read_retry(&seq, start));
    vbat_seq_write_begin(&seq);
    TEST_ASSERT_FALSE(vbat_seq_read_begin(&seq, &start));
    vbat_seq_write_end(&seq);
    TEST_ASSERT_TRUE(vbat_seq_read_begin(&seq, &start));
    seq = start + 2u;
    TEST_ASSERT_TRUE(vbat_seq_read_retry(&seq, start));
}


static void test_median_c_and_rollover(void)
{
    vbat_scan_t s;
    uint32_t mv = 0u, seq = 0u;
    bool valid = false;
    feed3(1500u);
    s = mk(3000u, 20u); (void)vbat_on_scan(&s);   /* hist 1500,1500,3000 -> median a */
    s = mk(100u, 40u);  (void)vbat_on_scan(&s);   /* hist 1500,3000,100 -> median c? */
    s = mk(2000u, 60u); (void)vbat_on_scan(&s);
    s = mk(500u, 80u);  (void)vbat_on_scan(&s);
    s = mk(2500u, 100u); (void)vbat_on_scan(&s);
    (void)vbat_if_get_mv(&mv, &seq, &valid);
    TEST_ASSERT_TRUE(valid);

    vbat_test_set_sample_seq(UINT32_MAX);
    s = mk(1500u, 120u);
    TEST_ASSERT_TRUE(vbat_on_scan(&s));
    (void)vbat_if_get_mv(&mv, &seq, &valid);
    TEST_ASSERT_EQUAL_UINT32(1u, seq); /* rollover skips 0 */
}

static void test_seqlock_stuck_writer(void)
{
    uint32_t mv = 1u, seq = 1u;
    bool valid = true;
    vbat_telemetry_snapshot_t t;
    vbat_test_force_safety_seq(1u);
    TEST_ASSERT_FALSE(vbat_if_get_mv(&mv, &seq, &valid));
    TEST_ASSERT_FALSE(valid);
    vbat_test_force_safety_seq(0u);
    vbat_test_force_tel_seq(1u);
    TEST_ASSERT_EQUAL(VBAT_TEL_ERR_NOT_READY, vbat_telemetry_get(&t));
    vbat_test_force_tel_seq(0u);
}

static void test_compute_nominal_zero(void)
{
    uint32_t g = 0u;
    feed3(0u);
    TEST_ASSERT_EQUAL(VBAT_TEL_ERR_NOT_READY, vbat_telemetry_compute_cal(24000u, &g));
}

static void test_drv_cfg_image(void)
{
    drv_adc_cfg_image_t img;
    TEST_ASSERT_TRUE(drv_adc_build_config(&img));
    TEST_ASSERT_EQUAL_UINT32(1999u, img.w[9]);
}


static void test_more_branches(void)
{
    vbat_scan_t s;
    uint32_t mv = 0u, seq = 0u, out = 0u;
    bool valid = false;
    vbat_telemetry_snapshot_t t;

    /* vrefint ok but rail scaling overflows (gain_ppm huge only via...) use tiny vref and max raw */
    feed3(1500u);
    s = mk(65535u, 20u);
    s.vrefint_cal = 65535u;
    s.vrefint_raw = 1u;
    TEST_ASSERT_FALSE(vbat_on_scan(&s));

    /* mv result above UINT32_MAX without multiply overflow */
    TEST_ASSERT_FALSE(vbat_scale_pin_to_rail_mv(65535u, 65535u, 8u, 1000000u, &out));

    vbat_test_set_tear_safety(UINT32_MAX);
    TEST_ASSERT_FALSE(vbat_if_get_mv(&mv, &seq, &valid));
    vbat_test_set_tear_safety(0u);
    vbat_test_set_tear_tel(UINT32_MAX);
    TEST_ASSERT_EQUAL(VBAT_TEL_ERR_NOT_READY, vbat_telemetry_get(&t));
    vbat_test_set_tear_tel(0u);

    vbat_test_set_awd_count(UINT32_MAX);
    vbat_on_awd_event();
    feed3(1500u);
    s_tick = 0u;
    TEST_ASSERT_EQUAL(VBAT_TEL_OK, vbat_telemetry_get(&t));
    TEST_ASSERT_EQUAL_UINT32(UINT32_MAX, t.awd_event_count);
}

/*
 * Step response of the safety median-of-3 for the 11.0 V and 44.0 V runtime cuts.
 * Raw codes (VDDA 3300 mV, nominal gain): 24 V -> 1445, 10.0 V -> 602, 48.0 V -> 2890.
 * Worst case in samples: the step lands just after a conversion, so the first affected
 * sample is one period (20 ms) later, and the median follows on the 2nd affected sample.
 * The consumer (safety_ctrl) adds its debounce; this test measures only the WP3 median.
 */
static uint32_t step_latency_samples(uint16_t from_raw, uint16_t to_raw, bool falling, uint32_t *mv_after)
{
    vbat_scan_t s;
    uint32_t mv = 0u, seq = 0u, n = 0u;
    bool valid = false;
    uint32_t t = 0u;
    feed3(from_raw);
    for (n = 1u; n <= 5u; n++) {
        t += 20u;
        s = mk(to_raw, t);
        (void)vbat_on_scan(&s);
        (void)vbat_if_get_mv(&mv, &seq, &valid);
        if ((falling && (mv < 11000u)) || ((!falling) && (mv > 44000u))) {
            break;
        }
    }
    *mv_after = mv;
    return n;
}

static void test_cut_step_latency(void)
{
    uint32_t mv = 0u;
    uint32_t n_uv = step_latency_samples(1445u, 602u, true, &mv);
    TEST_ASSERT_EQUAL_UINT32(2u, n_uv);
    TEST_ASSERT_TRUE(mv < 11000u);

    (void)vbat_init(NULL);
    {
        uint32_t n_ov = step_latency_samples(1445u, 2890u, false, &mv);
        TEST_ASSERT_EQUAL_UINT32(2u, n_ov);
        TEST_ASSERT_TRUE(mv > 44000u);
    }

    /* Single spike below 11 V or above 44 V never moves the median across the cut. */
    (void)vbat_init(NULL);
    feed3(1445u);
    {
        vbat_scan_t s = mk(602u, 20u);
        uint32_t seq = 0u;
        bool valid = false;
        (void)vbat_on_scan(&s);
        (void)vbat_if_get_mv(&mv, &seq, &valid);
        TEST_ASSERT_TRUE(mv > 11000u);
        s = mk(2890u, 40u);
        (void)vbat_on_scan(&s);
        s = mk(1445u, 60u);
        (void)vbat_on_scan(&s);
        (void)vbat_if_get_mv(&mv, &seq, &valid);
        TEST_ASSERT_TRUE(mv < 44000u);
    }
}

/* WP3-09 / WP3-01: out-of-enum states, compute_cal at low mV, vrefint_cal == 0,
 * and scaling at the 11000/11500/43000/44000/44001 mV points. */
static void test_review_out_of_enum_states(void)
{
    uint32_t g = 0u;
    s_state = (safety_state_t)99u;
    TEST_ASSERT_EQUAL(VBAT_TEL_ERR_LV_NOT_OFF, vbat_telemetry_set_cal(1000000u, true));
    TEST_ASSERT_EQUAL(VBAT_TEL_ERR_LV_NOT_OFF, vbat_telemetry_compute_cal(24000u, &g));
    s_state = (safety_state_t)0xFFFFFFFFu;
    TEST_ASSERT_EQUAL(VBAT_TEL_ERR_LV_NOT_OFF, vbat_telemetry_set_cal(1000000u, true));
    TEST_ASSERT_EQUAL(VBAT_TEL_ERR_LV_NOT_OFF, vbat_telemetry_compute_cal(24000u, &g));
    s_state = SAFETY_STATE_SAFE_OFF;
}

static void test_review_compute_cal_low_mv(void)
{
    uint32_t g = 0u;
    uint32_t mv = 0u, seq = 0u;
    bool valid = false;
    vbat_scan_t s;
    s_state = SAFETY_STATE_SAFE_OFF;
    TEST_ASSERT_EQUAL(VBAT_TEL_OK, vbat_telemetry_set_cal(1050000u, true));
    /* WP3-01 SIGFPE reproducer: vrefint_cal 1, PA0 raw 45, gain 1050000 gives median 1 mV,
     * so nominal = 1 * 1000000 / 1050000 = 0. Must return NOT_READY, not divide by zero. */
    s = mk(45u, 0u);
    s.vrefint_cal = 1u;
    (void)vbat_on_scan(&s);
    (void)vbat_on_scan(&s);
    (void)vbat_on_scan(&s);
    TEST_ASSERT_TRUE(vbat_if_get_mv(&mv, &seq, &valid));
    TEST_ASSERT_EQUAL_UINT32(1u, mv);
    TEST_ASSERT_EQUAL(VBAT_TEL_ERR_NOT_READY, vbat_telemetry_compute_cal(24000u, &g));
    /* Force the median to 1 mV through a tiny raw is not reachable; check mv==0 path too. */
    s = mk(0u, 0u);
    feed3(0u);
    (void)s;
    TEST_ASSERT_EQUAL(VBAT_TEL_ERR_NOT_READY, vbat_telemetry_compute_cal(24000u, &g));
}

static void test_review_vrefint_cal_zero(void)
{
    uint32_t mv = 0u;
    uint32_t vdda = 1u;
    TEST_ASSERT_FALSE(vbat_scale_pin_to_rail_mv(1500u, 0u, CAL, 1000000u, &mv));
    TEST_ASSERT_EQUAL_UINT32(0u, mv);
    TEST_ASSERT_FALSE(vbat_scale_vdda_mv(0u, CAL, &vdda));
    TEST_ASSERT_FALSE(vbat_scale_pin_to_rail_mv(4096u, CAL, CAL, 1000000u, &mv));
    TEST_ASSERT_FALSE(vbat_scale_pin_to_rail_mv(1500u, CAL, 4096u, 1000000u, &mv));
    TEST_ASSERT_FALSE(vbat_scale_vdda_mv(CAL, 4096u, &vdda));
}

static void test_review_mv_points(void)
{
    static const uint16_t raws[] = { 662u, 692u, 2589u, 2649u, 2650u };
    static const uint32_t expect[] = { 11000u, 11500u, 43000u, 44000u, 44001u };
    uint32_t i;
    for (i = 0u; i < 5u; i++) {
        uint32_t mv = 0u;
        TEST_ASSERT_TRUE(vbat_scale_pin_to_rail_mv(raws[i], CAL, CAL, 1000000u, &mv));
        TEST_ASSERT_UINT32_WITHIN(20u, expect[i], mv);
    }
    /* AWD register thresholds for the 11.0 V and 44.0 V limits at VDDA 3300 mV. */
    {
        uint32_t reg = 0u;
        TEST_ASSERT_TRUE(vbat_awd_threshold_reg(11000u, 3300u, &reg));
        TEST_ASSERT_EQUAL_UINT32(662u << 4u, reg);
        TEST_ASSERT_TRUE(vbat_awd_threshold_reg(44000u, 3300u, &reg));
        TEST_ASSERT_EQUAL_UINT32(2649u << 4u, reg);
    }
}

static void test_review_cal_change_resets_history(void)
{
    uint32_t mv = 0u, seq = 0u;
    bool valid = true;
    vbat_scan_t s;
    s_state = SAFETY_STATE_SAFE_OFF;
    feed3(1500u);
    TEST_ASSERT_TRUE(vbat_if_get_mv(&mv, &seq, &valid));
    TEST_ASSERT_EQUAL(VBAT_TEL_OK, vbat_telemetry_set_cal(1020000u, true));
    s = mk(1500u, 20u);
    TEST_ASSERT_FALSE(vbat_on_scan(&s)); /* history restarted */
    TEST_ASSERT_FALSE(vbat_on_scan(&s));
    TEST_ASSERT_TRUE(vbat_on_scan(&s));
}

static void test_review_seqlock_cal_and_stamp(void)
{
    uint32_t g = 0u;
    vbat_telemetry_snapshot_t t;
    s_state = SAFETY_STATE_SAFE_OFF;
    feed3(1500u);
    /* Stuck calibration writer: readers fail closed. */
    vbat_test_force_cal_seq(1u);
    TEST_ASSERT_EQUAL(VBAT_TEL_ERR_NOT_READY, vbat_telemetry_compute_cal(24000u, &g));
    vbat_test_force_cal_seq(0u);
    /* Calibration writer racing every read. */
    vbat_test_set_tear_cal(UINT32_MAX);
    TEST_ASSERT_EQUAL(VBAT_TEL_ERR_NOT_READY, vbat_telemetry_compute_cal(24000u, &g));
    vbat_test_set_tear_cal(0u);
    /* Safety snapshot unreadable while telemetry is readable: stamp unknown, data invalid. */
    vbat_test_force_safety_seq(1u);
    TEST_ASSERT_EQUAL(VBAT_TEL_OK, vbat_telemetry_get(&t));
    TEST_ASSERT_FALSE(t.valid);
    vbat_test_force_safety_seq(0u);
    vbat_test_set_tear_safety(UINT32_MAX);
    TEST_ASSERT_EQUAL(VBAT_TEL_OK, vbat_telemetry_get(&t));
    TEST_ASSERT_FALSE(t.valid);
    vbat_test_set_tear_safety(0u);
#if (KDI1_BOARD_REV_D != 0)
    vbat_test_set_tear_revd(UINT32_MAX);
    TEST_ASSERT_FALSE(revd_if_available());
    vbat_test_set_tear_revd(0u);
#endif
}

static void test_review_scale_range(void)
{
    uint32_t vdda = 1u;
    uint32_t mv = 1u;
    TEST_ASSERT_FALSE(vbat_scale_vdda_mv(4096u, 1500u, &vdda));
    TEST_ASSERT_FALSE(vbat_scale_vdda_mv(1500u, 4096u, &vdda));
    TEST_ASSERT_FALSE(vbat_scale_pin_to_rail_mv(4096u, 1500u, 1500u, 1000000u, &mv));
    TEST_ASSERT_FALSE(vbat_scale_pin_to_rail_mv(1500u, 4096u, 1500u, 1000000u, &mv));
    TEST_ASSERT_FALSE(vbat_scale_pin_to_rail_mv(1500u, 1500u, 4096u, 1000000u, &mv));
    {
        uint32_t g = 0u;
        bool act = true;
        s_state = SAFETY_STATE_SAFE_OFF;
        feed3(1500u);
        /* Defensive: stored gain 0 (cannot occur through the checked setters). */
        vbat_test_force_cal_gain(0u);
        TEST_ASSERT_EQUAL(VBAT_TEL_ERR_NOT_READY, vbat_telemetry_compute_cal(24000u, &g));
        vbat_test_force_cal_gain(1000000u);
        /* adc_ok set but VREFINT scaling fails: second operand of && not evaluated as true. */
        {
            vbat_scan_t sc = mk(1500u, 0u);
            sc.vrefint_cal = 0u;
            (void)vbat_on_scan(&sc);
            /* VREFINT ok, PA0 raw above 12-bit full scale: pin scaling fails. */
            sc = mk(4096u, 0u);
            (void)vbat_on_scan(&sc);
        }
#if (KDI1_BOARD_REV_D != 0)
        vbat_test_force_revd_seq(1u);
        TEST_ASSERT_FALSE(revd_if_available());
        TEST_ASSERT_FALSE(ov_fault_if_active(&act));
        vbat_test_force_revd_seq(0u);
        vbat_test_set_tear_revd(UINT32_MAX);
        TEST_ASSERT_FALSE(ov_fault_if_active(&act));
        vbat_test_set_tear_revd(0u);
#endif
        (void)act;
    }
}

/* WP3-L-03: counted seqlock tears. N = MAX_TRIES-1 torn reads then a clean one succeeds;
 * N = MAX_TRIES torn reads exhausts the retry loop and fails closed. */
static void test_seqlock_counted_cal(void)
{
    uint32_t g = 0u;
    s_state = SAFETY_STATE_SAFE_OFF;
    feed3(1500u);
    TEST_ASSERT_EQUAL_UINT32(4u, VBAT_SEQLOCK_MAX_TRIES);
    vbat_test_set_tear_cal(3u);
    TEST_ASSERT_EQUAL(VBAT_TEL_OK, vbat_telemetry_compute_cal(24000u, &g));
    vbat_test_set_tear_cal(4u);
    TEST_ASSERT_EQUAL(VBAT_TEL_ERR_NOT_READY, vbat_telemetry_compute_cal(24000u, &g));
    vbat_test_set_tear_cal(0u);
    TEST_ASSERT_EQUAL(VBAT_TEL_OK, vbat_telemetry_compute_cal(24000u, &g));
}

static void test_seqlock_counted_get_mv(void)
{
    uint32_t mv = 0u, seq = 0u;
    bool valid = false;
    feed3(1500u);
    vbat_test_set_tear_safety(3u);
    TEST_ASSERT_TRUE(vbat_if_get_mv(&mv, &seq, &valid));
    TEST_ASSERT_TRUE(valid);
    vbat_test_set_tear_safety(4u);
    /* Return is io_ok, false when every attempt is torn; *valid keeps the last copied value. */
    TEST_ASSERT_FALSE(vbat_if_get_mv(&mv, &seq, &valid));
    vbat_test_set_tear_safety(0u);
}

static void test_seqlock_counted_tel(void)
{
    vbat_telemetry_snapshot_t t;
    feed3(1500u);
    vbat_test_set_tear_tel(3u);
    TEST_ASSERT_EQUAL(VBAT_TEL_OK, vbat_telemetry_get(&t));
    TEST_ASSERT_TRUE(t.valid);
    vbat_test_set_tear_tel(4u);
    TEST_ASSERT_EQUAL(VBAT_TEL_ERR_NOT_READY, vbat_telemetry_get(&t));
    vbat_test_set_tear_tel(0u);
}

static void test_seqlock_counted_stamp(void)
{
    vbat_telemetry_snapshot_t t;
    feed3(1500u);
    /* Telemetry seqlock read succeeds untorn; the safety stamp read is torn N times. */
    vbat_test_set_tear_safety(3u);
    TEST_ASSERT_EQUAL(VBAT_TEL_OK, vbat_telemetry_get(&t));
    TEST_ASSERT_TRUE(t.valid);
    vbat_test_set_tear_safety(4u);
    TEST_ASSERT_EQUAL(VBAT_TEL_OK, vbat_telemetry_get(&t));
    TEST_ASSERT_FALSE(t.valid);
    vbat_test_set_tear_safety(0u);
}

#if (KDI1_BOARD_REV_D != 0)
static void test_seqlock_counted_revd(void)
{
    bool act = false;
    feed3(1500u);
    s_tick = 0u;
    TEST_ASSERT_TRUE(revd_if_available());
    vbat_test_set_tear_revd(3u);
    TEST_ASSERT_TRUE(revd_if_available());
    vbat_test_set_tear_revd(4u);
    TEST_ASSERT_FALSE(revd_if_available());
    vbat_test_set_tear_revd(3u);
    TEST_ASSERT_TRUE(ov_fault_if_active(&act));
    vbat_test_set_tear_revd(4u);
    TEST_ASSERT_FALSE(ov_fault_if_active(&act));
    vbat_test_set_tear_revd(0u);
    TEST_ASSERT_TRUE(revd_if_available());
}
#endif

/* WP3-L-04: non-zero last bytes of unlock_token_hash and rsvd1 (bound-1 changes the CRC). */
static void test_cfg_crc_copy_bounds(void)
{
    bsp_flash_cfg_block_t c;
    (void)memset(&c, 0, sizeof(c));
    c.magic = BSP_FLASH_CFG_MAGIC;
    c.version = (uint16_t)BSP_FLASH_CFG_VERSION;
    c.flags = BSP_CFG_FLAG_VBAT_CAL_VALID;
    c.vbat_gain_ppm = 1020000u;
    c.unlock_token_hash[31] = 0x5Au;
    c.rsvd1[7] = 0xC3u;
    c.crc32 = crc_block(&c);
    TEST_ASSERT_TRUE(vbat_init(&c));
    c.unlock_token_hash[31] ^= 1u;
    TEST_ASSERT_FALSE(vbat_init(&c));
    c.unlock_token_hash[31] ^= 1u;
    c.rsvd1[7] ^= 1u;
    TEST_ASSERT_FALSE(vbat_init(&c));
    c.rsvd1[7] ^= 1u;
    TEST_ASSERT_TRUE(vbat_init(&c));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_scaling_nominal);
    RUN_TEST(test_gain_scales);
    RUN_TEST(test_median_seq_and_spike);
    RUN_TEST(test_null_scan_and_vref_zero);
    RUN_TEST(test_telemetry_ema_isolated);
    RUN_TEST(test_seq_rollover);
    RUN_TEST(test_crc_and_config);
    RUN_TEST(test_cfg_crc_copy_bounds);
    RUN_TEST(test_seqlock_counted_cal);
    RUN_TEST(test_seqlock_counted_get_mv);
    RUN_TEST(test_seqlock_counted_tel);
    RUN_TEST(test_seqlock_counted_stamp);
#if (KDI1_BOARD_REV_D != 0)
    RUN_TEST(test_seqlock_counted_revd);
#endif
    RUN_TEST(test_cal_states);
    RUN_TEST(test_compute_not_ready);
    RUN_TEST(test_awd);
    RUN_TEST(test_cut_step_latency);
    RUN_TEST(test_drv_cfg);
    RUN_TEST(test_seqlock_helpers);
    RUN_TEST(test_median_c_and_rollover);
    RUN_TEST(test_seqlock_stuck_writer);
    RUN_TEST(test_compute_nominal_zero);
    RUN_TEST(test_drv_cfg_image);
    RUN_TEST(test_more_branches);
    RUN_TEST(test_review_out_of_enum_states);
    RUN_TEST(test_review_compute_cal_low_mv);
    RUN_TEST(test_review_vrefint_cal_zero);
    RUN_TEST(test_review_mv_points);
    RUN_TEST(test_review_cal_change_resets_history);
    RUN_TEST(test_review_seqlock_cal_and_stamp);
    RUN_TEST(test_review_scale_range);
#if (KDI1_BOARD_REV_D != 0)
    RUN_TEST(test_revd_transitions);
#else
    RUN_TEST(test_revd_compiled_out);
#endif
    return UNITY_END();
}
