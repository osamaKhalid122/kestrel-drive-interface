#if defined(SAFETY_CTRL_TEST_HOOKS) && defined(BUILD_PROFILE_RELEASE)
#error "SAFETY_CTRL_TEST_HOOKS hooks must not be compiled in a RELEASE build"
#endif
#include "unity.h"
#include "safety_ctrl.h"
#include "safety_ctrl_internal.h"
#include "lv_output_regs.h"
#include "safety_ram_sm3.h"
#include "program_flow.h"
#include "watchdog_gate.h"
#include "lv_state_machine.h"
#include "host_stubs.h"
#include "revd_if.h"

static safety_ctrl_cfg_t default_cfg(void)
{
    safety_ctrl_cfg_t cfg;
    cfg.allowed_sources_mask = SAFETY_ENABLE_SOURCES_MASK;
    cfg.require_unlock = SAFETY_REQUIRE_UNLOCK_DEFAULT;
    cfg.inv_fault_cuts_feed = SAFETY_INV_FAULT_CUTS_FEED_DEFAULT;
    return cfg;
}

static void step_ms(uint32_t dt_ms)
{
    g_stubs.now_ms += dt_ms;
    safety_ctrl_step();
}

static void feed_vbat(uint32_t mv, bool valid)
{
    g_stubs.vbat_mv = mv;
    g_stubs.vbat_valid = valid;
    g_stubs.vbat_io_ok = true;
    g_stubs.vbat_sample_seq++;
    g_stubs.lv_sample_seq++;
}

static uint32_t s_verdict_seq = 0u;

static bool send_verdict_at(bool pass, uint32_t ts_ms)
{
    supervision_verdict_t v;
    s_verdict_seq++;
    v.sequence = s_verdict_seq;
    v.timestamp_ms = ts_ms;
    v.pass_enc = pass ? SUPERVISION_PASS_ENC_TRUE : SUPERVISION_PASS_ENC_FALSE;
    v.failed_safety_mask = pass ? SUPERVISION_MASK_NONE : SUPERVISION_MASK_CAN_INV;
    v.degraded_qm_mask = SUPERVISION_MASK_NONE;
    return safety_ctrl_monitor_verdict(&v);
}

static bool send_verdict(bool pass)
{
    return send_verdict_at(pass, g_stubs.now_ms);
}

static void boot_to_standby(const safety_ctrl_cfg_t *cfg)
{
    safety_ctrl_init(cfg);
    (void)send_verdict(true);
    step_ms(1u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_STANDBY_LV_OFF, safety_ctrl_get_state());
}

static void reach_lv_on(const safety_ctrl_cfg_t *cfg)
{
    boot_to_standby(cfg);
    if (cfg->require_unlock) {
        TEST_ASSERT_TRUE(safety_ctrl_set_unlock(true, SAFETY_SRC_SERVICE_PORT));
        step_ms(1u);
    }
    g_stubs.readback_on = true;
    g_stubs.lv_out_mv = 24000u;
    TEST_ASSERT_TRUE(safety_ctrl_request(SAFETY_REQ_ENABLE, SAFETY_SRC_SERVICE_PORT));
    step_ms(1u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_LV_ENABLING, safety_ctrl_get_state());
    g_stubs.inv_telemetry_present = true;
    feed_vbat(24000u, true);
    step_ms(1u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_LV_ON, safety_ctrl_get_state());
}

void setUp(void)
{
    host_stubs_reset();
}

void tearDown(void)
{
}

/* 0. Pre-init calls safely ignored before first safety_ctrl_init() */
static void test_pre_init_calls_ignored(void)
{
    TEST_ASSERT_FALSE(safety_ctrl_request(SAFETY_REQ_ENABLE, SAFETY_SRC_SERVICE_PORT));
    (void)send_verdict(true);
    safety_ctrl_step();
    TEST_ASSERT_EQUAL_UINT32(0u, g_stubs.iwdg_refresh_calls);
}

/* 1. RAM_SM_3 + ED-26 asymmetric canonical booleans + FR-07 NULL guards + CRC-32 */
static void test_ram_sm3_and_ed26_booleans(void)
{
    safety_sm3_u32_t v;
    uint32_t out = 0u;
    bool b = false;

    /* NULL guards (incl. WP2-FR-07 ok_acc NULL checks) */
    safety_sm3_write(NULL, 1u);
    TEST_ASSERT_FALSE(safety_sm3_read(NULL, &out));
    TEST_ASSERT_FALSE(safety_sm3_read(&v, NULL));
    TEST_ASSERT_FALSE(safety_sm3_read_bool(&v, NULL));
    safety_sm3_read_acc(&v, &out, NULL);
    safety_sm3_read_bool_acc(&v, &b, NULL);

    safety_sm3_write(&v, 0x12345678u);
    TEST_ASSERT_TRUE(safety_sm3_read(&v, &out));
    TEST_ASSERT_EQUAL_HEX32(0x12345678u, out);

    /* Bit flip detected */
    v.inv ^= 0x00000010u;
    TEST_ASSERT_FALSE(safety_sm3_read(&v, &out));

    /* ED-26: Asymmetric canonical TRUE / FALSE */
    safety_sm3_write_bool(&v, true);
    TEST_ASSERT_EQUAL_HEX32(SAFETY_BOOL_TRUE, v.val);
    TEST_ASSERT_EQUAL_HEX32(~SAFETY_BOOL_TRUE, v.inv);
    TEST_ASSERT_TRUE(safety_sm3_read_bool(&v, &b));
    TEST_ASSERT_TRUE(b);

    safety_sm3_write_bool(&v, false);
    TEST_ASSERT_EQUAL_HEX32(SAFETY_BOOL_FALSE, v.val);
    TEST_ASSERT_EQUAL_HEX32(~SAFETY_BOOL_FALSE, v.inv);
    TEST_ASSERT_TRUE(safety_sm3_read_bool(&v, &b));
    TEST_ASSERT_FALSE(b);

    /* ED-26: Swapping val and inv on FALSE cannot turn it into TRUE */
    {
        const uint32_t tmp = v.val;
        v.val = v.inv;
        v.inv = tmp;
        TEST_ASSERT_FALSE(safety_sm3_read_bool(&v, &b));
    }

    /* ED-26: Non-canonical value with valid inverse MUST fault */
    safety_sm3_write(&v, 0x12345678u);
    TEST_ASSERT_FALSE(safety_sm3_read_bool(&v, &b));

    /* CRC-32 sanity + NULL guard */
    TEST_ASSERT_EQUAL_HEX32(0x00000000u, safety_crc32(NULL, 4u));
    {
        const uint8_t msg[9] = { '1','2','3','4','5','6','7','8','9' };
        TEST_ASSERT_EQUAL_HEX32(0xCBF43926u, safety_crc32(msg, sizeof(msg)));
    }
}

/* 2. Program flow 7-step signature (ED-23) + bounds (ED-30) + skip & repeat (WP2-FR-05) */
static void test_program_flow_and_bounds(void)
{
    program_flow_t pf;
    uint32_t s = 0u;

    program_flow_init(NULL);
    program_flow_mark(NULL, PF_STEP_CYCLE_BEGIN);
    TEST_ASSERT_FALSE(program_flow_verify_and_reset(NULL));

    program_flow_init(&pf);
    for (s = 0u; s < PF_STEP_COUNT; s++) {
        program_flow_mark(&pf, (pf_step_t)s);
    }
    TEST_ASSERT_TRUE(program_flow_verify_and_reset(&pf));
    /* Reset to seed -> immediate re-verify fails */
    TEST_ASSERT_FALSE(program_flow_verify_and_reset(&pf));

    /* Out-of-order fails */
    program_flow_mark(&pf, PF_STEP_SAMPLE_INPUTS);
    program_flow_mark(&pf, PF_STEP_CYCLE_BEGIN);
    TEST_ASSERT_FALSE(program_flow_verify_and_reset(&pf));

    /* WP2-FR-05: Single skipped step (0,1,2,4,5,6 — missing step 3) MUST fail */
    program_flow_init(&pf);
    program_flow_mark(&pf, PF_STEP_CYCLE_BEGIN);
    program_flow_mark(&pf, PF_STEP_SAMPLE_INPUTS);
    program_flow_mark(&pf, PF_STEP_DRAIN_QUEUES);
    program_flow_mark(&pf, PF_STEP_SM_TRANSITION);
    program_flow_mark(&pf, PF_STEP_APPLY_OUTPUT);
    program_flow_mark(&pf, PF_STEP_WDG_EVAL);
    TEST_ASSERT_FALSE(program_flow_verify_and_reset(&pf));

    /* WP2-FR-05: Single repeated step (0,1,2,2,3,4,5,6) MUST fail */
    program_flow_init(&pf);
    program_flow_mark(&pf, PF_STEP_CYCLE_BEGIN);
    program_flow_mark(&pf, PF_STEP_SAMPLE_INPUTS);
    program_flow_mark(&pf, PF_STEP_DRAIN_QUEUES);
    program_flow_mark(&pf, PF_STEP_DRAIN_QUEUES);
    program_flow_mark(&pf, PF_STEP_SM_FAULT_EVAL);
    program_flow_mark(&pf, PF_STEP_SM_TRANSITION);
    program_flow_mark(&pf, PF_STEP_APPLY_OUTPUT);
    program_flow_mark(&pf, PF_STEP_WDG_EVAL);
    TEST_ASSERT_FALSE(program_flow_verify_and_reset(&pf));

    /* ED-30: Out-of-range step poisons signature */
    program_flow_init(&pf);
    program_flow_mark(&pf, (pf_step_t)PF_STEP_COUNT);
    TEST_ASSERT_FALSE(program_flow_verify_and_reset(&pf));

    /* Corrupted RAM_SM_3 in program_flow_mark */
    program_flow_init(&pf);
    pf.sig_sm3.inv ^= 1u;
    program_flow_mark(&pf, PF_STEP_CYCLE_BEGIN);
    TEST_ASSERT_FALSE(program_flow_verify_and_reset(&pf));
}

/* 3. GPIO register init ordering (TSR-01) and GPIO_SM_0 verify (ED-11) */
static void test_lv_output_regs_and_verify(void)
{
    lv_gpio_regs_t regs;
    regs.MODER = 0xFFFFFFFFu;
    regs.OTYPER = 0xFFFFFFFFu;
    regs.OSPEEDR = 0xFFFFFFFFu;
    regs.PUPDR = 0xFFFFFFFFu;
    regs.IDR = 0u;
    regs.ODR = 0xFFFFFFFFu;
    regs.BSRR = 0u;

    TEST_ASSERT_FALSE(lv_output_regs_init_safe(NULL));
    lv_output_regs_set(NULL, true);
    TEST_ASSERT_FALSE(lv_output_regs_verify_config(NULL, false));

    TEST_ASSERT_TRUE(lv_output_regs_init_safe(&regs));
    TEST_ASSERT_EQUAL_HEX32(LV_PD3_BSRR_RESET, regs.BSRR);
    TEST_ASSERT_EQUAL_HEX32(0u, regs.ODR & LV_PD3_ODR_MASK);
    TEST_ASSERT_EQUAL_HEX32(LV_PD3_MODER_OUTPUT, regs.MODER & LV_PD3_MODER_MASK);
    TEST_ASSERT_TRUE(lv_output_regs_verify_config(&regs, false));
    TEST_ASSERT_FALSE(lv_output_regs_verify_config(&regs, true));

    lv_output_regs_set(&regs, true);
    TEST_ASSERT_EQUAL_HEX32(LV_PD3_BSRR_SET, regs.BSRR);
    TEST_ASSERT_TRUE(lv_output_regs_verify_config(&regs, true));

    /* Corrupt each field verified by GPIO_SM_0 */
    regs.MODER &= ~LV_PD3_MODER_MASK;
    TEST_ASSERT_FALSE(lv_output_regs_verify_config(&regs, true));
    regs.MODER |= LV_PD3_MODER_OUTPUT;

    regs.OTYPER |= LV_PD3_OTYPER_MASK;
    TEST_ASSERT_FALSE(lv_output_regs_verify_config(&regs, true));
    regs.OTYPER &= ~LV_PD3_OTYPER_MASK;

    regs.PUPDR |= (1u << 6u);
    TEST_ASSERT_FALSE(lv_output_regs_verify_config(&regs, true));
    regs.PUPDR &= ~LV_PD3_PUPDR_MASK;

    lv_output_regs_set(&regs, false);
    TEST_ASSERT_TRUE(lv_output_regs_verify_config(&regs, false));

    /* Verify init sequence in safety_ctrl_init(): latch low BEFORE MODER output */
    {
        const safety_ctrl_cfg_t cfg = default_cfg();
        safety_ctrl_init(&cfg);
        TEST_ASSERT_GREATER_OR_EQUAL_UINT32(2u, g_stubs.lv_log_count);
        TEST_ASSERT_EQUAL_UINT32(STUB_LV_EVT_LATCH_LOW, g_stubs.lv_log[0]);
        TEST_ASSERT_EQUAL_UINT32(STUB_LV_EVT_MODER_OUTPUT, g_stubs.lv_log[1]);
        TEST_ASSERT_FALSE(g_stubs.lv_output_state);
    }
}

/* 4. ED-07 cfg validation & init GPIO_SM_0 failure -> non-clearable FAULT_OFF */
static void test_init_validation_and_pre_init_guards(void)
{
    safety_ctrl_cfg_t bad = default_cfg();

    /* NULL cfg */
    safety_ctrl_init(NULL);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_FAULT_OFF, safety_ctrl_get_state());
    TEST_ASSERT_BITS(SAFETY_FAULT_INTERNAL, SAFETY_FAULT_INTERNAL, safety_ctrl_get_status().fault_flags);
    step_ms(50u);
    TEST_ASSERT_EQUAL_UINT32(0u, g_stubs.iwdg_refresh_calls);
    TEST_ASSERT_TRUE(safety_ctrl_clear_fault(SAFETY_SRC_SERVICE_PORT));
    step_ms(1u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_FAULT_OFF, safety_ctrl_get_state());
    TEST_ASSERT_EQUAL_UINT32(SAFETY_REFUSE_NON_CLEARABLE_FAULT, safety_ctrl_get_status().last_refusal);

    /* Zero mask */
    bad.allowed_sources_mask = 0u;
    safety_ctrl_init(&bad);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_FAULT_OFF, safety_ctrl_get_state());

    /* Out-of-range mask bit */
    bad.allowed_sources_mask = 0x10u;
    safety_ctrl_init(&bad);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_FAULT_OFF, safety_ctrl_get_state());

    /* GPIO_SM_0 failure at init */
    bad = default_cfg();
    g_stubs.lv_verify_force_fail = true;
    safety_ctrl_init(&bad);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_FAULT_OFF, safety_ctrl_get_state());
    TEST_ASSERT_BITS(SAFETY_FAULT_INTERNAL, SAFETY_FAULT_INTERNAL, safety_ctrl_get_status().fault_flags);
}

/* 5. ED-22 (no refresh before t0+50 ms) & ED-03 (T1 waits for monitor) & ED-28 (grace expiry -> non-clearable FAULT_OFF) */
static void test_startup_grace_ed22_and_ed28_expiry(void)
{
    const safety_ctrl_cfg_t cfg = default_cfg();
    safety_ctrl_init(&cfg);

    /* Before 50 ms: zero IWDG refreshes (ED-22: avoids ~25 ms IWDG_WINR closed window) */
    step_ms(1u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_SAFE_OFF, safety_ctrl_get_state());
    TEST_ASSERT_EQUAL_UINT32(0u, g_stubs.iwdg_refresh_calls);
    TEST_ASSERT_TRUE(safety_ctrl_get_status().in_startup_grace);

    /* Requests in SAFE_OFF */
    TEST_ASSERT_TRUE(safety_ctrl_request(SAFETY_REQ_ENABLE, SAFETY_SRC_SERVICE_PORT));
    step_ms(1u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_REFUSE_MONITOR_NOT_READY, safety_ctrl_get_status().last_refusal);
    TEST_ASSERT_TRUE(safety_ctrl_clear_fault(SAFETY_SRC_SERVICE_PORT));
    step_ms(1u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_REFUSE_WRONG_STATE, safety_ctrl_get_status().last_refusal);
    TEST_ASSERT_TRUE(safety_ctrl_set_unlock(true, SAFETY_SRC_SERVICE_PORT));
    step_ms(1u);
    TEST_ASSERT_TRUE(safety_ctrl_get_status().unlocked);

    /* At t0 + 49 ms: still 0 refreshes */
    g_stubs.now_ms = 49u;
    safety_ctrl_step();
    TEST_ASSERT_EQUAL_UINT32(0u, g_stubs.iwdg_refresh_calls);

    /* At t0 + 50 ms: FIRST refresh occurs cleanly outside WINR */
    g_stubs.now_ms = 50u;
    safety_ctrl_step();
    TEST_ASSERT_EQUAL_UINT32(1u, g_stubs.iwdg_refresh_calls);
    TEST_ASSERT_TRUE(safety_ctrl_get_status().iwdg_refreshed_last_cycle);

    /* At t0 + 100 ms: SECOND refresh (still in grace < 150 ms) */
    g_stubs.now_ms = 100u;
    safety_ctrl_step();
    TEST_ASSERT_EQUAL_UINT32(2u, g_stubs.iwdg_refresh_calls);

    /* At t0 + 149 ms: still in SAFE_OFF grace */
    g_stubs.now_ms = 149u;
    safety_ctrl_step();
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_SAFE_OFF, safety_ctrl_get_state());
    TEST_ASSERT_EQUAL_UINT32(2u, g_stubs.iwdg_refresh_calls);

    /* ED-28: At t0 + 150 ms: grace expires -> latches SUPERVISION, FAULT_OFF, no refresh */
    g_stubs.now_ms = 150u;
    safety_ctrl_step();
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_FAULT_OFF, safety_ctrl_get_state());
    TEST_ASSERT_BITS(SAFETY_FAULT_SUPERVISION, SAFETY_FAULT_SUPERVISION, safety_ctrl_get_status().fault_flags);
    TEST_ASSERT_EQUAL_UINT32(2u, g_stubs.iwdg_refresh_calls);

    /* ED-28: Late monitor pass at t0 + 155 ms CANNOT recover to STANDBY or refresh IWDG */
    g_stubs.now_ms = 155u;
    (void)send_verdict(true);
    safety_ctrl_step();
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_FAULT_OFF, safety_ctrl_get_state());
    TEST_ASSERT_EQUAL_UINT32(2u, g_stubs.iwdg_refresh_calls);

    /* ED-28: CLEAR_FAULT refused as NON_CLEARABLE_FAULT (clear only on reset) */
    TEST_ASSERT_TRUE(safety_ctrl_clear_fault(SAFETY_SRC_SERVICE_PORT));
    step_ms(1u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_FAULT_OFF, safety_ctrl_get_state());
    TEST_ASSERT_EQUAL_UINT32(SAFETY_REFUSE_NON_CLEARABLE_FAULT, safety_ctrl_get_status().last_refusal);
}

/* 6. ED-04 monitor verdict age (>150 ms = fail) & ED-27/FR-05 depth-4 queue draining + queue-full staleness */
static void test_monitor_ed04_and_ed27(void)
{
    const safety_ctrl_cfg_t cfg = default_cfg();
    boot_to_standby(&cfg);

    /* Exactly 150 ms age -> still fresh and allows refresh at t=50, 100, 150 */
    g_stubs.now_ms = 50u;
    safety_ctrl_step();
    TEST_ASSERT_EQUAL_UINT32(1u, g_stubs.iwdg_refresh_calls);

    g_stubs.now_ms = 150u;
    safety_ctrl_step();
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_STANDBY_LV_OFF, safety_ctrl_get_state());
    TEST_ASSERT_EQUAL_UINT32(2u, g_stubs.iwdg_refresh_calls);

    /* At 151 ms age (> 150 ms) -> SUPERVISION fault & IWDG withheld */
    g_stubs.now_ms = 151u;
    safety_ctrl_step();
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_FAULT_OFF, safety_ctrl_get_state());
    TEST_ASSERT_BITS(SAFETY_FAULT_SUPERVISION, SAFETY_FAULT_SUPERVISION, safety_ctrl_get_status().fault_flags);
    TEST_ASSERT_EQUAL_UINT32(2u, g_stubs.iwdg_refresh_calls);

    /* ED-27: Depth-4 queue draining [false, true] in same cycle MUST latch fail */
    host_stubs_reset();
    boot_to_standby(&cfg);
    (void)send_verdict(false);
    (void)send_verdict(true);
    step_ms(50u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_FAULT_OFF, safety_ctrl_get_state());
    TEST_ASSERT_BITS(SAFETY_FAULT_SUPERVISION, SAFETY_FAULT_SUPERVISION, safety_ctrl_get_status().fault_flags);
    TEST_ASSERT_EQUAL_UINT32(0u, g_stubs.iwdg_refresh_calls);

    /* ED-27 & WP2-FR-05: Queue-full drops newest verdict -> advance past 150 ms -> staleness fails supervision */
    host_stubs_reset();
    boot_to_standby(&cfg);
    /* Push 4 items at t=1 (fills depth-4 queue), then advance to t=100 and push 5th (dropped!) */
    (void)send_verdict(true);
    (void)send_verdict(true);
    (void)send_verdict(true);
    (void)send_verdict(true);
    g_stubs.now_ms = 100u;
    (void)send_verdict(true); /* dropped because queue is full */
    safety_ctrl_step();               /* drains the 4 items from t=1; newest timestamp is t=1 */
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_STANDBY_LV_OFF, safety_ctrl_get_state());
    TEST_ASSERT_EQUAL_UINT32(1u, g_stubs.iwdg_refresh_calls);
    /* At t=152 (age = 152 - 1 = 151 ms > 150 ms): staleness rule MUST fault and withhold IWDG */
    g_stubs.now_ms = 152u;
    safety_ctrl_step();
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_FAULT_OFF, safety_ctrl_get_state());
    TEST_ASSERT_BITS(SAFETY_FAULT_SUPERVISION, SAFETY_FAULT_SUPERVISION, safety_ctrl_get_status().fault_flags);
    TEST_ASSERT_EQUAL_UINT32(1u, g_stubs.iwdg_refresh_calls);

    /* AC-W1-01: NULL verdict rejected */
    TEST_ASSERT_FALSE(safety_ctrl_monitor_verdict(NULL));

    /* AC-W1-01: Non-canonical pass_enc latches fail */
    host_stubs_reset();
    boot_to_standby(&cfg);
    {
        const supervision_verdict_t v_bad = { 10u, g_stubs.now_ms, 0x12345678u, 0u, 0u };
        TEST_ASSERT_TRUE(safety_ctrl_monitor_verdict(&v_bad));
    }
    step_ms(1u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_FAULT_OFF, safety_ctrl_get_state());
    TEST_ASSERT_BITS(SAFETY_FAULT_SUPERVISION, SAFETY_FAULT_SUPERVISION, safety_ctrl_get_status().fault_flags);

    /* AC-W1-01: pass_enc == TRUE with non-zero failed_safety_mask latches fail */
    host_stubs_reset();
    boot_to_standby(&cfg);
    {
        const supervision_verdict_t v_mask = { 11u, g_stubs.now_ms, SUPERVISION_PASS_ENC_TRUE, SUPERVISION_MASK_CAN_INV, 0u };
        TEST_ASSERT_TRUE(safety_ctrl_monitor_verdict(&v_mask));
    }
    step_ms(1u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_FAULT_OFF, safety_ctrl_get_state());
    TEST_ASSERT_BITS(SAFETY_FAULT_SUPERVISION, SAFETY_FAULT_SUPERVISION, safety_ctrl_get_status().fault_flags);

    /* AC-W1-01: Wrap-safe freshness across uint32_t rollover (ts=0xFFFFFFF0u -> 0x86u fresh, 0x87u stale) */
    host_stubs_reset();
    g_stubs.now_ms = 0xFFFFFFF0u;
    safety_ctrl_init(&cfg);
    TEST_ASSERT_TRUE(send_verdict_at(true, 0xFFFFFFF0u));
    g_stubs.now_ms = 0xFFFFFFF1u;
    safety_ctrl_step();
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_STANDBY_LV_OFF, safety_ctrl_get_state());
    g_stubs.now_ms = 0x00000086u; /* (uint32_t)(0x86 - 0xFFFFFFF0) == 150u -> FRESH */
    safety_ctrl_step();
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_STANDBY_LV_OFF, safety_ctrl_get_state());
    g_stubs.now_ms = 0x00000087u; /* (uint32_t)(0x87 - 0xFFFFFFF0) == 151u -> STALE */
    safety_ctrl_step();
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_FAULT_OFF, safety_ctrl_get_state());
    TEST_ASSERT_BITS(SAFETY_FAULT_SUPERVISION, SAFETY_FAULT_SUPERVISION, safety_ctrl_get_status().fault_flags);
}

/* 7. Startup self-test fail & 3-state runtime self-test (ED-09: PASS / PENDING timeout / FAIL) */
static void test_selftest_startup_and_runtime(void)
{
    const safety_ctrl_cfg_t cfg = default_cfg();

    /* Startup self-test fail in SAFE_OFF -> non-clearable FAULT_OFF */
    g_stubs.selftest_passed = false;
    safety_ctrl_init(&cfg);
    step_ms(1u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_FAULT_OFF, safety_ctrl_get_state());
    TEST_ASSERT_BITS(SAFETY_FAULT_SELFTEST, SAFETY_FAULT_SELFTEST, safety_ctrl_get_status().fault_flags);
    TEST_ASSERT_TRUE(safety_ctrl_clear_fault(SAFETY_SRC_SERVICE_PORT));
    step_ms(1u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_REFUSE_NON_CLEARABLE_FAULT, safety_ctrl_get_status().last_refusal);

    /* Runtime self-test PENDING -> recovers on PASS before 1000 ms, faults at >= 1000 ms */
    host_stubs_reset();
    boot_to_standby(&cfg);
    g_stubs.runtime_selftest = SELFTEST_PENDING;
    step_ms(10u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_STANDBY_LV_OFF, safety_ctrl_get_state());
    (void)send_verdict(true);
    step_ms(100u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_STANDBY_LV_OFF, safety_ctrl_get_state());
    g_stubs.runtime_selftest = SELFTEST_PASS;
    step_ms(10u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_STANDBY_LV_OFF, safety_ctrl_get_state());

    /* Now PENDING until >= 1000 ms timeout -> SELFTEST fault */
    g_stubs.runtime_selftest = SELFTEST_PENDING;
    step_ms(10u);
    {
        uint32_t k = 0u;
        for (k = 0u; k < 10u; k++) {
            (void)send_verdict(true);
            step_ms(100u);
        }
    }
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_FAULT_OFF, safety_ctrl_get_state());
    TEST_ASSERT_BITS(SAFETY_FAULT_SELFTEST, SAFETY_FAULT_SELFTEST, safety_ctrl_get_status().fault_flags);

    /* Runtime self-test immediate FAIL */
    host_stubs_reset();
    boot_to_standby(&cfg);
    g_stubs.runtime_selftest = SELFTEST_FAIL;
    step_ms(1u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_FAULT_OFF, safety_ctrl_get_state());
    TEST_ASSERT_BITS(SAFETY_FAULT_SELFTEST, SAFETY_FAULT_SELFTEST, safety_ctrl_get_status().fault_flags);
}

/* 8. Enable guards (incl. WP2-FR-09 stale VBAT seq in STANDBY), unlock/lock (ED-18), & ED-08 precedence */
static void test_enable_guards_unlock_and_ed08_precedence(void)
{
    const safety_ctrl_cfg_t cfg = default_cfg();
    TEST_ASSERT_TRUE(SAFETY_REQUIRE_UNLOCK_DEFAULT);
    TEST_ASSERT_TRUE(cfg.require_unlock);
    boot_to_standby(&cfg);

    /* Disallowed source on ENABLE & UNLOCK */
    TEST_ASSERT_TRUE(safety_ctrl_request(SAFETY_REQ_ENABLE, SAFETY_SRC_HOST_ETHERNET));
    step_ms(1u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_REFUSE_DISALLOWED_SOURCE, safety_ctrl_get_status().last_refusal);

    TEST_ASSERT_TRUE(safety_ctrl_set_unlock(true, SAFETY_SRC_HOST_ETHERNET));
    step_ms(1u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_REFUSE_DISALLOWED_SOURCE, safety_ctrl_get_status().last_refusal);
    TEST_ASSERT_FALSE(safety_ctrl_get_status().unlocked);

    /* Locked refusal */
    TEST_ASSERT_TRUE(safety_ctrl_request(SAFETY_REQ_ENABLE, SAFETY_SRC_SERVICE_PORT));
    step_ms(1u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_REFUSE_LOCKED, safety_ctrl_get_status().last_refusal);

    /* Unlock & lock */
    TEST_ASSERT_TRUE(safety_ctrl_set_unlock(true, SAFETY_SRC_SERVICE_PORT));
    step_ms(1u);
    TEST_ASSERT_TRUE(safety_ctrl_get_status().unlocked);
    TEST_ASSERT_TRUE(safety_ctrl_set_unlock(false, SAFETY_SRC_SERVICE_PORT));
    step_ms(1u);
    TEST_ASSERT_FALSE(safety_ctrl_get_status().unlocked);
    TEST_ASSERT_TRUE(safety_ctrl_set_unlock(true, SAFETY_SRC_SERVICE_PORT));
    step_ms(1u);

    /* WP2-FR-09: Frozen VBAT sample_seq (> 60 ms) in STANDBY_LV_OFF MUST be refused on ENABLE */
    step_ms(61u);
    TEST_ASSERT_TRUE(safety_ctrl_request(SAFETY_REQ_ENABLE, SAFETY_SRC_SERVICE_PORT));
    step_ms(1u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_STANDBY_LV_OFF, safety_ctrl_get_state());
    TEST_ASSERT_EQUAL_UINT32(SAFETY_REFUSE_VBAT_INVALID, safety_ctrl_get_status().last_refusal);
    TEST_ASSERT_FALSE(g_stubs.lv_output_state);

    /* Fresh VBAT sample clears staleness in STANDBY */
    feed_vbat(24000u, true);
    (void)send_verdict(true);
    step_ms(1u);

    /* VBAT invalid & out-of-range enable window refusals (11.5 - 43.0 V) */
    g_stubs.vbat_valid = false;
    TEST_ASSERT_TRUE(safety_ctrl_request(SAFETY_REQ_ENABLE, SAFETY_SRC_SERVICE_PORT));
    step_ms(1u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_REFUSE_VBAT_INVALID, safety_ctrl_get_status().last_refusal);

    feed_vbat(11499u, true);
    TEST_ASSERT_TRUE(safety_ctrl_request(SAFETY_REQ_ENABLE, SAFETY_SRC_SERVICE_PORT));
    step_ms(1u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_REFUSE_VBAT_OUT_OF_RANGE, safety_ctrl_get_status().last_refusal);

    feed_vbat(43001u, true);
    TEST_ASSERT_TRUE(safety_ctrl_request(SAFETY_REQ_ENABLE, SAFETY_SRC_SERVICE_PORT));
    step_ms(1u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_REFUSE_VBAT_OUT_OF_RANGE, safety_ctrl_get_status().last_refusal);

    /* ED-08: Same-cycle REQ_ENABLE + REQ_DISABLE -> DISABLE wins, single lv_output_set() call */
    feed_vbat(24000u, true);
    {
        const uint32_t before_calls = g_stubs.lv_set_calls;
        TEST_ASSERT_TRUE(safety_ctrl_request(SAFETY_REQ_ENABLE, SAFETY_SRC_SERVICE_PORT));
        TEST_ASSERT_TRUE(safety_ctrl_request(SAFETY_REQ_DISABLE, SAFETY_SRC_HOST_ETHERNET));
        TEST_ASSERT_TRUE(safety_ctrl_request(SAFETY_REQ_ENABLE, SAFETY_SRC_SERVICE_PORT));
        step_ms(1u);
        TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_STANDBY_LV_OFF, safety_ctrl_get_state());
        TEST_ASSERT_FALSE(g_stubs.lv_output_state);
        TEST_ASSERT_EQUAL_UINT32(before_calls + 1u, g_stubs.lv_set_calls);
    }

    /* Request API rejects non-ENABLE/DISABLE & queue overflow */
    TEST_ASSERT_FALSE(safety_ctrl_request(SAFETY_REQ_NONE, SAFETY_SRC_SERVICE_PORT));
    {
        uint32_t i = 0u;
        for (i = 0u; i < SAFETY_CTRL_QUEUE_DEPTH; i++) {
            TEST_ASSERT_TRUE(safety_ctrl_request(SAFETY_REQ_DISABLE, SAFETY_SRC_SERVICE_PORT));
        }
        TEST_ASSERT_FALSE(safety_ctrl_request(SAFETY_REQ_DISABLE, SAFETY_SRC_SERVICE_PORT));
    }
    step_ms(1u);
}

/* 9. Full lifecycle: LV_ENABLING (disable / timeout / telemetry), LV_ON, SHUTDOWN (ack / timeout / retry) */
static void test_lifecycle_enabling_on_shutdown(void)
{
    const safety_ctrl_cfg_t cfg = default_cfg();

    /* LV_ENABLING -> DISABLE -> STANDBY_LV_OFF */
    boot_to_standby(&cfg);
    TEST_ASSERT_TRUE(safety_ctrl_set_unlock(true, SAFETY_SRC_SERVICE_PORT));
    step_ms(1u);
    g_stubs.readback_on = true;
    g_stubs.lv_out_mv = 24000u;
    TEST_ASSERT_TRUE(safety_ctrl_request(SAFETY_REQ_ENABLE, SAFETY_SRC_SERVICE_PORT));
    step_ms(1u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_LV_ENABLING, safety_ctrl_get_state());
    TEST_ASSERT_TRUE(g_stubs.lv_output_state);

    /* Wrong-state & invalid-src in LV_ENABLING */
    TEST_ASSERT_TRUE(safety_ctrl_request(SAFETY_REQ_ENABLE, SAFETY_SRC_SERVICE_PORT));
    step_ms(1u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_REFUSE_WRONG_STATE, safety_ctrl_get_status().last_refusal);
    TEST_ASSERT_TRUE(safety_ctrl_request(SAFETY_REQ_DISABLE, (safety_source_t)99u));
    step_ms(1u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_REFUSE_DISALLOWED_SOURCE, safety_ctrl_get_status().last_refusal);

    TEST_ASSERT_TRUE(safety_ctrl_request(SAFETY_REQ_DISABLE, SAFETY_SRC_HOST_ETHERNET));
    step_ms(1u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_STANDBY_LV_OFF, safety_ctrl_get_state());
    TEST_ASSERT_FALSE(g_stubs.lv_output_state);

    /* LV_ENABLING -> 5000 ms telemetry timeout -> FAULT_OFF */
    feed_vbat(24000u, true);
    TEST_ASSERT_TRUE(safety_ctrl_request(SAFETY_REQ_ENABLE, SAFETY_SRC_SERVICE_PORT));
    step_ms(1u);
    {
        uint32_t t = 0u;
        for (t = 0u; t < 100u; t++) {
            (void)send_verdict(true);
            feed_vbat(24000u, true);
            step_ms(50u);
        }
    }
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_FAULT_OFF, safety_ctrl_get_state());
    TEST_ASSERT_BITS(SAFETY_FAULT_TELEMETRY_TIMEOUT, SAFETY_FAULT_TELEMETRY_TIMEOUT, safety_ctrl_get_status().fault_flags);

    /* LV_ON -> SHUTDOWN (send_disable retry, wrong-state enable, clean ack) -> STANDBY */
    host_stubs_reset();
    reach_lv_on(&cfg);
    TEST_ASSERT_TRUE(safety_ctrl_request(SAFETY_REQ_ENABLE, SAFETY_SRC_SERVICE_PORT));
    step_ms(1u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_REFUSE_WRONG_STATE, safety_ctrl_get_status().last_refusal);
    TEST_ASSERT_TRUE(safety_ctrl_request(SAFETY_REQ_DISABLE, (safety_source_t)99u));
    step_ms(1u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_REFUSE_DISALLOWED_SOURCE, safety_ctrl_get_status().last_refusal);

    g_stubs.inv_send_disable_ok = false;
    TEST_ASSERT_TRUE(safety_ctrl_request(SAFETY_REQ_DISABLE, SAFETY_SRC_SERVICE_PORT));
    step_ms(1u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_SHUTDOWN, safety_ctrl_get_state());
    TEST_ASSERT_EQUAL_UINT32(1u, g_stubs.inv_send_disable_calls);

    /* Next cycle retries inverter_if_send_disable and succeeds; ENABLE refused in SHUTDOWN */
    g_stubs.inv_send_disable_ok = true;
    TEST_ASSERT_TRUE(safety_ctrl_request(SAFETY_REQ_ENABLE, SAFETY_SRC_SERVICE_PORT));
    step_ms(1u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_REFUSE_WRONG_STATE, safety_ctrl_get_status().last_refusal);
    TEST_ASSERT_EQUAL_UINT32(2u, g_stubs.inv_send_disable_calls);

    /* ED-10: inv_fault_active in SHUTDOWN does NOT force FAULT_OFF */
    g_stubs.inv_fault_active = true;
    TEST_ASSERT_TRUE(safety_ctrl_request(SAFETY_REQ_DISABLE, (safety_source_t)99u));
    step_ms(1u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_SHUTDOWN, safety_ctrl_get_state());
    TEST_ASSERT_EQUAL_UINT32(SAFETY_REFUSE_DISALLOWED_SOURCE, safety_ctrl_get_status().last_refusal);
    TEST_ASSERT_EQUAL_UINT32(2u, g_stubs.inv_send_disable_calls);

    /* Ack -> STANDBY */
    g_stubs.inv_is_disabled = true;
    step_ms(1u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_STANDBY_LV_OFF, safety_ctrl_get_state());
    TEST_ASSERT_FALSE(safety_ctrl_get_status().shutdown_timed_out);
    TEST_ASSERT_FALSE(g_stubs.lv_output_state);

    /* SHUTDOWN 2000 ms timeout -> STANDBY with shutdown_timed_out = true */
    host_stubs_reset();
    reach_lv_on(&cfg);
    TEST_ASSERT_TRUE(safety_ctrl_request(SAFETY_REQ_DISABLE, SAFETY_SRC_SERVICE_PORT));
    step_ms(1u);
    {
        uint32_t t = 0u;
        for (t = 0u; t < 40u; t++) {
            (void)send_verdict(true);
            feed_vbat(24000u, true);
            step_ms(50u);
        }
    }
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_STANDBY_LV_OFF, safety_ctrl_get_state());
    TEST_ASSERT_TRUE(safety_ctrl_get_status().shutdown_timed_out);
}

/* 10. VBAT sample_seq 3-new-sample debounce (UV & OV) + >60 ms stale fault (AC-01, ED-29) */
static void test_vbat_debounce_and_stale(void)
{
    const safety_ctrl_cfg_t cfg = default_cfg();
    reach_lv_on(&cfg);

    /* WP2-FR-15: 11000 mV for 3 consecutive new sample_seq values MUST stay LV_ON */
    feed_vbat(11000u, true); step_ms(20u);
    feed_vbat(11000u, true); step_ms(20u);
    feed_vbat(11000u, true); step_ms(20u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_LV_ON, safety_ctrl_get_state());
    TEST_ASSERT_TRUE(safety_ctrl_get_status().lv_commanded);

    /* 2 UV new samples (10999 mV) + 1 in-range sample resets debounce */
    feed_vbat(10999u, true);
    step_ms(20u);
    feed_vbat(10999u, true);
    step_ms(20u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_LV_ON, safety_ctrl_get_state());
    feed_vbat(24000u, true);
    step_ms(20u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_LV_ON, safety_ctrl_get_state());

    /* Same sample_seq repeated for 50 ms does NOT advance OOR count */
    feed_vbat(10999u, true);
    step_ms(10u);
    step_ms(10u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_LV_ON, safety_ctrl_get_state());

    /* 2nd and 3rd NEW UV samples -> VBAT_UNDERVOLT cut */
    (void)send_verdict(true);
    feed_vbat(10999u, true);
    step_ms(20u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_LV_ON, safety_ctrl_get_state());
    feed_vbat(10999u, true);
    step_ms(20u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_FAULT_OFF, safety_ctrl_get_state());
    TEST_ASSERT_BITS(SAFETY_FAULT_VBAT_UNDERVOLT, SAFETY_FAULT_VBAT_UNDERVOLT, safety_ctrl_get_status().fault_flags);

    /* Clear fault refused while VBAT still out of enable window, then accepted at 24 V */
    TEST_ASSERT_TRUE(safety_ctrl_clear_fault(SAFETY_SRC_HOST_ETHERNET));
    step_ms(1u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_REFUSE_DISALLOWED_SOURCE, safety_ctrl_get_status().last_refusal);
    TEST_ASSERT_TRUE(safety_ctrl_clear_fault(SAFETY_SRC_SERVICE_PORT));
    step_ms(1u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_REFUSE_CAUSE_STILL_ACTIVE, safety_ctrl_get_status().last_refusal);
    feed_vbat(24000u, true);
    TEST_ASSERT_TRUE(safety_ctrl_clear_fault(SAFETY_SRC_SERVICE_PORT));
    step_ms(1u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_STANDBY_LV_OFF, safety_ctrl_get_state());

    /* WP2.1 OV boundary: 44000 mV (3+ new samples) MUST NOT trip */
    host_stubs_reset();
    reach_lv_on(&cfg);
    feed_vbat(44000u, true); step_ms(20u);
    feed_vbat(44000u, true); step_ms(20u);
    feed_vbat(44000u, true); step_ms(20u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_LV_ON, safety_ctrl_get_state());
    TEST_ASSERT_TRUE(safety_ctrl_get_status().lv_commanded);

    /* WP2.1 OV boundary: 44001 mV MUST NOT trip after 2 new sample_seq values; MUST trip on 3rd */
    (void)send_verdict(true);
    feed_vbat(44001u, true); step_ms(20u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_LV_ON, safety_ctrl_get_state());
    feed_vbat(44001u, true); step_ms(20u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_LV_ON, safety_ctrl_get_state());
    feed_vbat(44001u, true); step_ms(20u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_FAULT_OFF, safety_ctrl_get_state());
    TEST_ASSERT_FALSE(safety_ctrl_get_status().lv_commanded);
    TEST_ASSERT_BITS(SAFETY_FAULT_VBAT_OVERVOLT, SAFETY_FAULT_VBAT_OVERVOLT, safety_ctrl_get_status().fault_flags);

    /* Stale sample_seq (> 60 ms without increment) -> VBAT_INVALID */
    host_stubs_reset();
    reach_lv_on(&cfg);
    step_ms(60u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_LV_ON, safety_ctrl_get_state());
    step_ms(1u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_FAULT_OFF, safety_ctrl_get_state());
    TEST_ASSERT_BITS(SAFETY_FAULT_VBAT_INVALID, SAFETY_FAULT_VBAT_INVALID, safety_ctrl_get_status().fault_flags);

    /* Invalid flag -> immediate VBAT_INVALID */
    host_stubs_reset();
    reach_lv_on(&cfg);
    g_stubs.vbat_io_ok = false;
    step_ms(1u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_FAULT_OFF, safety_ctrl_get_state());
    TEST_ASSERT_BITS(SAFETY_FAULT_VBAT_INVALID, SAFETY_FAULT_VBAT_INVALID, safety_ctrl_get_status().fault_flags);
}

/* 11. Inverter fault in LV_ON, FAULT_OFF matrix cells, periodic GPIO_SM_0 mismatch & FR-03 non-clearable INTERNAL */
static void test_inv_fault_fault_off_matrix_and_gpio_sm0(void)
{
    const safety_ctrl_cfg_t cfg = default_cfg();
    reach_lv_on(&cfg);

    g_stubs.inv_fault_active = true;
    step_ms(1u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_FAULT_OFF, safety_ctrl_get_state());
    TEST_ASSERT_BITS(SAFETY_FAULT_INV_FAULT, SAFETY_FAULT_INV_FAULT, safety_ctrl_get_status().fault_flags);

    /* FAULT_OFF matrix: ENABLE refused, DISABLE valid/invalid src, CLEAR while active */
    TEST_ASSERT_TRUE(safety_ctrl_request(SAFETY_REQ_ENABLE, SAFETY_SRC_SERVICE_PORT));
    step_ms(1u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_REFUSE_FAULT_LATCHED, safety_ctrl_get_status().last_refusal);
    TEST_ASSERT_TRUE(safety_ctrl_request(SAFETY_REQ_DISABLE, SAFETY_SRC_SERVICE_PORT));
    step_ms(1u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_REFUSE_NONE, safety_ctrl_get_status().last_refusal);
    TEST_ASSERT_TRUE(safety_ctrl_request(SAFETY_REQ_DISABLE, (safety_source_t)99u));
    step_ms(1u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_REFUSE_DISALLOWED_SOURCE, safety_ctrl_get_status().last_refusal);
    TEST_ASSERT_TRUE(safety_ctrl_clear_fault(SAFETY_SRC_SERVICE_PORT));
    step_ms(1u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_REFUSE_CAUSE_STILL_ACTIVE, safety_ctrl_get_status().last_refusal);

    g_stubs.inv_fault_active = false;
    TEST_ASSERT_TRUE(safety_ctrl_clear_fault(SAFETY_SRC_SERVICE_PORT));
    step_ms(1u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_STANDBY_LV_OFF, safety_ctrl_get_state());

    /* Periodic GPIO_SM_0 mismatch at 100 ms -> SAFETY_FAULT_INTERNAL */
    g_stubs.lv_verify_force_fail = true;
    (void)send_verdict(true);
    step_ms(100u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_FAULT_OFF, safety_ctrl_get_state());
    TEST_ASSERT_BITS(SAFETY_FAULT_INTERNAL, SAFETY_FAULT_INTERNAL, safety_ctrl_get_status().fault_flags);

    /* WP2-FR-03: SAFETY_FAULT_INTERNAL is reset-only; CLEAR_FAULT MUST return NON_CLEARABLE_FAULT */
    g_stubs.lv_verify_force_fail = false;
    TEST_ASSERT_TRUE(safety_ctrl_clear_fault(SAFETY_SRC_SERVICE_PORT));
    step_ms(1u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_FAULT_OFF, safety_ctrl_get_state());
    TEST_ASSERT_EQUAL_UINT32(SAFETY_REFUSE_NON_CLEARABLE_FAULT, safety_ctrl_get_status().last_refusal);
}

/* 12. Fault injection: RAM_SM_3 (seq/wg/last_refresh/sm/cfg/pf), invalid-state default:, seqlock fallback */
static void test_fault_injection_ram_sm3_invalid_state_and_seqlock(void)
{
    const safety_ctrl_cfg_t cfg = default_cfg();

    /* Corrupt sequence RAM_SM_3 */
    boot_to_standby(&cfg);
    safety_ctrl_test_corrupt_seq();
    step_ms(50u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_FAULT_OFF, safety_ctrl_get_state());
    TEST_ASSERT_BITS(SAFETY_FAULT_INTERNAL, SAFETY_FAULT_INTERNAL, safety_ctrl_get_status().fault_flags);
    TEST_ASSERT_EQUAL_UINT32(0u, g_stubs.iwdg_refresh_calls);

    /* Corrupt watchdog_gate monitor_pass RAM_SM_3 */
    host_stubs_reset();
    boot_to_standby(&cfg);
    safety_ctrl_test_corrupt_wg();
    step_ms(50u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_FAULT_OFF, safety_ctrl_get_state());
    TEST_ASSERT_EQUAL_UINT32(0u, g_stubs.iwdg_refresh_calls);

    /* WP2-FR-02 & WP2-FR-05: Corrupt s_wg.last_refresh_ms while in LV_ON -> immediate FAULT_OFF & PD3 LOW */
    host_stubs_reset();
    reach_lv_on(&cfg);
    TEST_ASSERT_TRUE(g_stubs.lv_output_state);
    safety_ctrl_test_corrupt_wg_last_refresh();
    feed_vbat(24000u, true);
    step_ms(50u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_FAULT_OFF, safety_ctrl_get_state());
    TEST_ASSERT_FALSE(g_stubs.lv_output_state);
    TEST_ASSERT_BITS(SAFETY_FAULT_INTERNAL, SAFETY_FAULT_INTERNAL, safety_ctrl_get_status().fault_flags);
    TEST_ASSERT_EQUAL_UINT32(0u, g_stubs.iwdg_refresh_calls);

    /* Corrupt state machine RAM_SM_3 */
    host_stubs_reset();
    boot_to_standby(&cfg);
    safety_ctrl_test_corrupt_sm();
    step_ms(50u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_FAULT_OFF, safety_ctrl_get_state());
    TEST_ASSERT_EQUAL_UINT32(0u, g_stubs.iwdg_refresh_calls);

    /* Corrupt cfg -> CRC-32 mismatch */
    host_stubs_reset();
    boot_to_standby(&cfg);
    safety_ctrl_test_corrupt_cfg();
    step_ms(50u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_FAULT_OFF, safety_ctrl_get_state());
    TEST_ASSERT_BITS(SAFETY_FAULT_INTERNAL, SAFETY_FAULT_INTERNAL, safety_ctrl_get_status().fault_flags);

    /* Corrupt program flow signature */
    host_stubs_reset();
    boot_to_standby(&cfg);
    safety_ctrl_test_corrupt_pf();
    step_ms(50u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_FAULT_OFF, safety_ctrl_get_state());
    TEST_ASSERT_EQUAL_UINT32(0u, g_stubs.iwdg_refresh_calls);

    /* ED-01: Invalid state -> default: recovery -> FAULT_OFF, INTERNAL, no IWDG refresh */
    host_stubs_reset();
    reach_lv_on(&cfg);
    safety_ctrl_test_inject_invalid_state();
    step_ms(50u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_FAULT_OFF, safety_ctrl_get_state());
    TEST_ASSERT_FALSE(g_stubs.lv_output_state);
    TEST_ASSERT_BITS(SAFETY_FAULT_INTERNAL, SAFETY_FAULT_INTERNAL, safety_ctrl_get_status().fault_flags);
    TEST_ASSERT_EQUAL_UINT32(0u, g_stubs.iwdg_refresh_calls);

    /* ED-25: Seqlock retry exhaustion returns defined safe fallback */
    host_stubs_reset();
    boot_to_standby(&cfg);
    TEST_ASSERT_GREATER_THAN_UINT32(0u, safety_ctrl_sequence());
    safety_ctrl_test_set_snap_seq_odd(true);
    {
        const safety_status_t fb = safety_ctrl_get_status();
        TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_FAULT_OFF, fb.state);
        TEST_ASSERT_EQUAL_HEX32(SAFETY_FAULT_INTERNAL, fb.fault_flags);
        TEST_ASSERT_FALSE(fb.lv_commanded);
    }
    safety_ctrl_test_set_snap_seq_odd(false);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_STANDBY_LV_OFF, safety_ctrl_get_state());
}

/* 13. Direct unit NULL/boundary checks & WP2-FR-09 explicit pass&& check on watchdog_gate */
static void test_direct_module_null_and_boundaries(void)
{
    watchdog_gate_t wg;
    watchdog_monitor_status_t mst;
    watchdog_eval_t ev;
    program_flow_t pf;
    lv_sm_t sm;
    lv_sm_inputs_t in = {0};
    lv_sm_outputs_t out = {0};

    watchdog_gate_init(NULL, 0u);
    watchdog_gate_record_verdict(NULL, NULL);
    watchdog_gate_mark_refreshed(NULL, 0u);
    TEST_ASSERT_FALSE(watchdog_gate_peek_monitor(NULL, 0u, &mst));
    TEST_ASSERT_FALSE(watchdog_gate_peek_monitor(&wg, 0u, NULL));
    program_flow_init(&pf);
    watchdog_gate_eval(NULL, &pf, 0u, SAFETY_STATE_SAFE_OFF, true, &ev);
    watchdog_gate_init(&wg, 0u);
    watchdog_gate_eval(&wg, &pf, 0u, SAFETY_STATE_SAFE_OFF, true, NULL);
    /* Non-SAFE_OFF without monitor report -> gate_ok = false */
    watchdog_gate_eval(&wg, &pf, 10u, SAFETY_STATE_STANDBY_LV_OFF, true, &ev);
    TEST_ASSERT_FALSE(ev.gate_ok);

    /* WP2-FR-09: Defense-in-depth pass == false with reported == true && !fail_latched -> gate_ok = false */
    { const supervision_verdict_t v_ok = { 1u, 10u, SUPERVISION_PASS_ENC_TRUE, 0u, 0u }; watchdog_gate_record_verdict(&wg, &v_ok); watchdog_gate_record_verdict(&wg, NULL); }
    safety_sm3_write_bool(&wg.monitor_pass, false);
    TEST_ASSERT_TRUE(watchdog_gate_peek_monitor(&wg, 20u, &mst));
    TEST_ASSERT_FALSE(mst.fresh_pass);
    TEST_ASSERT_TRUE(mst.supervision_fault);
    watchdog_gate_eval(&wg, &pf, 20u, SAFETY_STATE_STANDBY_LV_OFF, true, &ev);
    TEST_ASSERT_FALSE(ev.gate_ok);

    TEST_ASSERT_FALSE(lv_sm_init(NULL, NULL, 0u));
    lv_sm_mark_disable_sent(NULL);
    lv_sm_force_internal_fault(NULL, 0u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_FAULT_OFF, lv_sm_get_state(NULL));
    TEST_ASSERT_EQUAL_HEX32(SAFETY_FAULT_INTERNAL, lv_sm_get_fault_flags(NULL));
    TEST_ASSERT_FALSE(lv_sm_get_lv_cmd(NULL));
    TEST_ASSERT_FALSE(lv_sm_get_unlocked(NULL));
    TEST_ASSERT_FALSE(lv_sm_get_shutdown_timed_out(NULL));
    lv_sm_step(NULL, &pf, &in, &out);
    lv_sm_step(&sm, &pf, NULL, &out);
    lv_sm_step(&sm, &pf, &in, NULL);
}

/* 14. WP2-FR-05: uint32_t tick wraparound (0xFFFFFFF0u -> 0x00000010u+) across EVERY timer */
static void test_tick_wraparound_all_timers(void)
{
    const safety_ctrl_cfg_t cfg = default_cfg();

    /* (A) Startup grace (150 ms) & IWDG 50 ms decimation across 0xFFFFFFF0 -> 0x00000010+ */
    g_stubs.now_ms = 0xFFFFFFF0u;
    safety_ctrl_init(&cfg);
    step_ms(49u); /* 0x00000021: 49 ms elapsed -> no refresh yet */
    TEST_ASSERT_EQUAL_UINT32(0u, g_stubs.iwdg_refresh_calls);
    step_ms(1u);  /* 50 ms elapsed -> first refresh across wrap */
    TEST_ASSERT_EQUAL_UINT32(1u, g_stubs.iwdg_refresh_calls);
    step_ms(99u); /* 149 ms elapsed -> still in SAFE_OFF grace */
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_SAFE_OFF, safety_ctrl_get_state());
    step_ms(1u);  /* 150 ms elapsed -> grace expires -> FAULT_OFF (SUPERVISION) */
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_FAULT_OFF, safety_ctrl_get_state());
    TEST_ASSERT_BITS(SAFETY_FAULT_SUPERVISION, SAFETY_FAULT_SUPERVISION, safety_ctrl_get_status().fault_flags);

    /* (B) Monitor verdict 150 ms staleness across wrap */
    host_stubs_reset();
    g_stubs.now_ms = 0xFFFFFFF0u;
    boot_to_standby(&cfg);
    step_ms(149u); /* age = 150 ms -> still fresh */
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_STANDBY_LV_OFF, safety_ctrl_get_state());
    step_ms(1u);   /* age = 151 ms -> SUPERVISION fault */
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_FAULT_OFF, safety_ctrl_get_state());
    TEST_ASSERT_BITS(SAFETY_FAULT_SUPERVISION, SAFETY_FAULT_SUPERVISION, safety_ctrl_get_status().fault_flags);

    /* (C) VBAT 60 ms staleness across wrap */
    host_stubs_reset();
    g_stubs.now_ms = 0xFFFFFFF0u;
    reach_lv_on(&cfg);
    step_ms(60u); /* 0x0000002F: exactly 60 ms -> still OK */
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_LV_ON, safety_ctrl_get_state());
    step_ms(1u);  /* 61 ms -> VBAT_INVALID */
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_FAULT_OFF, safety_ctrl_get_state());
    TEST_ASSERT_BITS(SAFETY_FAULT_VBAT_INVALID, SAFETY_FAULT_VBAT_INVALID, safety_ctrl_get_status().fault_flags);

    /* (D) T_boot (5000 ms) across wrap */
    host_stubs_reset();
    g_stubs.now_ms = 0xFFFFFFF0u;
    boot_to_standby(&cfg);
    TEST_ASSERT_TRUE(safety_ctrl_set_unlock(true, SAFETY_SRC_SERVICE_PORT));
    step_ms(1u);
    g_stubs.readback_on = true;
    g_stubs.lv_out_mv = 24000u;
    TEST_ASSERT_TRUE(safety_ctrl_request(SAFETY_REQ_ENABLE, SAFETY_SRC_SERVICE_PORT));
    step_ms(1u);
    {
        uint32_t k = 0u;
        for (k = 0u; k < 100u; k++) {
            (void)send_verdict(true);
            feed_vbat(24000u, true);
            step_ms(50u);
        }
    }
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_FAULT_OFF, safety_ctrl_get_state());
    TEST_ASSERT_BITS(SAFETY_FAULT_TELEMETRY_TIMEOUT, SAFETY_FAULT_TELEMETRY_TIMEOUT, safety_ctrl_get_status().fault_flags);

    /* (E) T_shutdown (2000 ms) across wrap */
    host_stubs_reset();
    g_stubs.now_ms = 0xFFFFFFF0u;
    reach_lv_on(&cfg);
    TEST_ASSERT_TRUE(safety_ctrl_request(SAFETY_REQ_DISABLE, SAFETY_SRC_SERVICE_PORT));
    step_ms(1u);
    {
        uint32_t k = 0u;
        for (k = 0u; k < 40u; k++) {
            (void)send_verdict(true);
            feed_vbat(24000u, true);
            step_ms(50u);
        }
    }
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_STANDBY_LV_OFF, safety_ctrl_get_state());
    TEST_ASSERT_TRUE(safety_ctrl_get_status().shutdown_timed_out);

    /* (F) Runtime self-test (1000 ms) & GPIO_SM_0 verify (100 ms) across wrap */
    host_stubs_reset();
    g_stubs.now_ms = 0xFFFFFFF0u;
    boot_to_standby(&cfg);
    g_stubs.runtime_selftest = SELFTEST_PENDING;
    step_ms(10u); /* starts pending at 0xFFFFFFFB */
    {
        uint32_t k = 0u;
        for (k = 0u; k < 10u; k++) {
            (void)send_verdict(true);
            step_ms(100u);
        }
    }
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_FAULT_OFF, safety_ctrl_get_state());
    TEST_ASSERT_BITS(SAFETY_FAULT_SELFTEST, SAFETY_FAULT_SELFTEST, safety_ctrl_get_status().fault_flags);

    host_stubs_reset();
    g_stubs.now_ms = 0xFFFFFFF0u;
    boot_to_standby(&cfg);
    g_stubs.lv_verify_force_fail = true;
    (void)send_verdict(true);
    step_ms(100u); /* crosses 0xFFFFFFFF -> 0x00000055 */
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_FAULT_OFF, safety_ctrl_get_state());
    TEST_ASSERT_BITS(SAFETY_FAULT_INTERNAL, SAFETY_FAULT_INTERNAL, safety_ctrl_get_status().fault_flags);

#if (SAFETY_CTRL_BOARD_REV_D != 0)
    /* (G) Rev D ON persistence (> 500 ms) & OFF blanking (499/500/501 ms) across 0xFFFFFFFF wrap */
    host_stubs_reset();
    g_stubs.now_ms = 0xFFFFFF00u;
    reach_lv_on(&cfg);
    g_stubs.lv_out_mv = 0u; /* OFF while commanded ON */
    feed_vbat(24000u, true);
    step_ms(1u); /* t0 of persistence */
    {
        uint32_t k = 0u;
        for (k = 0u; k < 10u; k++) {
            (void)send_verdict(true);
            feed_vbat(24000u, true);
            step_ms(50u); /* total 500 ms across 0xFFFFFFFF wrap */
        }
        /* At exactly 500 ms persistence -> still LV_ON (fault requires > 500 ms) */
        TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_LV_ON, safety_ctrl_get_state());
        feed_vbat(24000u, true);
        step_ms(1u); /* 501 ms -> LV_PLAUSIBILITY fault */
        TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_FAULT_OFF, safety_ctrl_get_state());
        TEST_ASSERT_BITS(SAFETY_FAULT_LV_PLAUSIBILITY, SAFETY_FAULT_LV_PLAUSIBILITY,
                         safety_ctrl_get_status().fault_flags);
    }

    /* OFF blanking 499 / 500 / 501 ms across 0xFFFFFFFF wrap */
    host_stubs_reset();
    g_stubs.now_ms = 0xFFFFFF00u;
    reach_lv_on(&cfg);
    TEST_ASSERT_TRUE(safety_ctrl_request(SAFETY_REQ_DISABLE, SAFETY_SRC_SERVICE_PORT));
    g_stubs.inv_is_disabled = true;
    step_ms(1u); /* enters SHUTDOWN */
    step_ms(1u); /* completes SHUTDOWN -> STANDBY_LV_OFF, t_off recorded */
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_STANDBY_LV_OFF, safety_ctrl_get_state());
    g_stubs.lv_out_mv = 24000u; /* stuck-on while commanded OFF */
    {
        uint32_t k = 0u;
        for (k = 0u; k < 9u; k++) {
            (void)send_verdict(true);
            feed_vbat(24000u, true);
            step_ms(50u); /* 450 ms */
        }
        (void)send_verdict(true);
        feed_vbat(24000u, true);
        step_ms(49u); /* 499 ms -> still blanked */
        TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_STANDBY_LV_OFF, safety_ctrl_get_state());
        step_ms(1u);  /* 500 ms -> still blanked */
        TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_STANDBY_LV_OFF, safety_ctrl_get_state());
        step_ms(1u);  /* 501 ms -> immediate LV_STUCK_ON */
        TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_FAULT_OFF, safety_ctrl_get_state());
        TEST_ASSERT_BITS(SAFETY_FAULT_LV_STUCK_ON, SAFETY_FAULT_LV_STUCK_ON,
                         safety_ctrl_get_status().fault_flags);
    }
#endif
}

/* 15. Remaining matrix cells, inv_fault_cuts_feed=false, SHUTDOWN T11 override, & deep RAM_SM_3 faults */
static void test_matrix_completeness_and_deep_faults(void)
{
    safety_ctrl_cfg_t cfg = default_cfg();
    cfg.require_unlock = false; /* Exercise require_unlock=false branch for 100% MCDC */

    /* Invalid source on ENABLE, vbat_io_ok=false on ENABLE, CLEAR_FAULT in STANDBY */
    boot_to_standby(&cfg);
    TEST_ASSERT_TRUE(safety_ctrl_request(SAFETY_REQ_ENABLE, (safety_source_t)99u));
    step_ms(1u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_REFUSE_DISALLOWED_SOURCE, safety_ctrl_get_status().last_refusal);

    g_stubs.vbat_io_ok = false;
    TEST_ASSERT_TRUE(safety_ctrl_request(SAFETY_REQ_ENABLE, SAFETY_SRC_SERVICE_PORT));
    step_ms(1u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_REFUSE_VBAT_INVALID, safety_ctrl_get_status().last_refusal);
    g_stubs.vbat_io_ok = true;

    TEST_ASSERT_TRUE(safety_ctrl_clear_fault(SAFETY_SRC_SERVICE_PORT));
    step_ms(1u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_REFUSE_WRONG_STATE, safety_ctrl_get_status().last_refusal);

    /* Corrupt last_vbat_seq_sm3 in STANDBY_LV_OFF -> INTERNAL fault */
    safety_ctrl_test_corrupt_vbat_seq_sm3();
    step_ms(1u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_FAULT_OFF, safety_ctrl_get_state());
    TEST_ASSERT_BITS(SAFETY_FAULT_INTERNAL, SAFETY_FAULT_INTERNAL, safety_ctrl_get_status().fault_flags);

    /* CLEAR_FAULT in LV_ENABLING & LV_ON & SHUTDOWN + valid DISABLE in SHUTDOWN + T11 VBAT invalid override */
    host_stubs_reset();
    boot_to_standby(&cfg);
    g_stubs.readback_on = true;
    g_stubs.lv_out_mv = 24000u;
    TEST_ASSERT_TRUE(safety_ctrl_request(SAFETY_REQ_ENABLE, SAFETY_SRC_SERVICE_PORT));
    step_ms(1u);
    TEST_ASSERT_TRUE(safety_ctrl_clear_fault(SAFETY_SRC_SERVICE_PORT));
    step_ms(1u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_REFUSE_WRONG_STATE, safety_ctrl_get_status().last_refusal);

    g_stubs.inv_telemetry_present = true;
    feed_vbat(24000u, true);
    step_ms(1u);
    TEST_ASSERT_TRUE(safety_ctrl_clear_fault(SAFETY_SRC_SERVICE_PORT));
    step_ms(1u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_REFUSE_WRONG_STATE, safety_ctrl_get_status().last_refusal);

    TEST_ASSERT_TRUE(safety_ctrl_request(SAFETY_REQ_DISABLE, SAFETY_SRC_SERVICE_PORT));
    step_ms(1u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_SHUTDOWN, safety_ctrl_get_state());
    TEST_ASSERT_TRUE(safety_ctrl_clear_fault(SAFETY_SRC_SERVICE_PORT));
    step_ms(1u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_REFUSE_WRONG_STATE, safety_ctrl_get_status().last_refusal);
    TEST_ASSERT_TRUE(safety_ctrl_request(SAFETY_REQ_DISABLE, SAFETY_SRC_SERVICE_PORT));
    step_ms(1u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_SHUTDOWN, safety_ctrl_get_state());

    /* T11: immediate-cut VBAT invalid overrides SHUTDOWN -> FAULT_OFF */
    g_stubs.vbat_valid = false;
    step_ms(1u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_FAULT_OFF, safety_ctrl_get_state());
    TEST_ASSERT_BITS(SAFETY_FAULT_VBAT_INVALID, SAFETY_FAULT_VBAT_INVALID, safety_ctrl_get_status().fault_flags);

    /* CLEAR_FAULT refused when vbat_io_ok=false or vbat_valid=false or vbat out-of-window or common_fault active */
    g_stubs.vbat_io_ok = false;
    TEST_ASSERT_TRUE(safety_ctrl_clear_fault(SAFETY_SRC_SERVICE_PORT));
    step_ms(1u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_REFUSE_CAUSE_STILL_ACTIVE, safety_ctrl_get_status().last_refusal);
    g_stubs.vbat_io_ok = true;
    g_stubs.vbat_valid = false;
    TEST_ASSERT_TRUE(safety_ctrl_clear_fault(SAFETY_SRC_SERVICE_PORT));
    step_ms(1u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_REFUSE_CAUSE_STILL_ACTIVE, safety_ctrl_get_status().last_refusal);
    g_stubs.vbat_valid = true;
    g_stubs.vbat_mv = 11400u;
    TEST_ASSERT_TRUE(safety_ctrl_clear_fault(SAFETY_SRC_SERVICE_PORT));
    step_ms(1u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_REFUSE_CAUSE_STILL_ACTIVE, safety_ctrl_get_status().last_refusal);
    g_stubs.vbat_mv = 43500u;
    TEST_ASSERT_TRUE(safety_ctrl_clear_fault(SAFETY_SRC_SERVICE_PORT));
    step_ms(1u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_REFUSE_CAUSE_STILL_ACTIVE, safety_ctrl_get_status().last_refusal);
    g_stubs.vbat_mv = 24000u;
    step_ms(200u);
    TEST_ASSERT_TRUE(safety_ctrl_clear_fault(SAFETY_SRC_SERVICE_PORT));
    step_ms(1u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_REFUSE_CAUSE_STILL_ACTIVE, safety_ctrl_get_status().last_refusal);

    /* inv_fault_cuts_feed = false -> inverter fault does NOT cut feed in LV_ON and does not block CLEAR_FAULT */
    host_stubs_reset();
    cfg.inv_fault_cuts_feed = false;
    reach_lv_on(&cfg);
    g_stubs.inv_fault_active = true;
    feed_vbat(24000u, true);
    step_ms(1u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_LV_ON, safety_ctrl_get_state());
    g_stubs.vbat_valid = false;
    step_ms(1u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_FAULT_OFF, safety_ctrl_get_state());
    g_stubs.vbat_valid = true;
    TEST_ASSERT_TRUE(safety_ctrl_clear_fault(SAFETY_SRC_SERVICE_PORT));
    step_ms(1u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_STANDBY_LV_OFF, safety_ctrl_get_state());

    /* SAFE_OFF internal/gpio_sm0 and runtime_selftest faults */
    host_stubs_reset();
    cfg = default_cfg();
    safety_ctrl_init(&cfg);
    g_stubs.lv_verify_force_fail = true;
    step_ms(100u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_FAULT_OFF, safety_ctrl_get_state());
    TEST_ASSERT_BITS(SAFETY_FAULT_INTERNAL, SAFETY_FAULT_INTERNAL, safety_ctrl_get_status().fault_flags);

    host_stubs_reset();
    safety_ctrl_init(&cfg);
    safety_ctrl_test_corrupt_seq();
    step_ms(1u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_FAULT_OFF, safety_ctrl_get_state());
    TEST_ASSERT_BITS(SAFETY_FAULT_INTERNAL, SAFETY_FAULT_INTERNAL, safety_ctrl_get_status().fault_flags);

    host_stubs_reset();
    safety_ctrl_init(&cfg);
    g_stubs.runtime_selftest = SELFTEST_FAIL;
    step_ms(1u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_FAULT_OFF, safety_ctrl_get_state());
    TEST_ASSERT_BITS(SAFETY_FAULT_SELFTEST, SAFETY_FAULT_SELFTEST, safety_ctrl_get_status().fault_flags);

    /* Corrupt vbat RAM_SM_3 in LV_ON, runtime selftest RAM_SM_3, and seqlock mid-read tear (ED-25) */
    host_stubs_reset();
    reach_lv_on(&cfg);
    safety_ctrl_test_corrupt_vbat_sm3();
    step_ms(1u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_FAULT_OFF, safety_ctrl_get_state());
    TEST_ASSERT_BITS(SAFETY_FAULT_INTERNAL, SAFETY_FAULT_INTERNAL, safety_ctrl_get_status().fault_flags);

    host_stubs_reset();
    boot_to_standby(&cfg);
    safety_ctrl_test_corrupt_rt_st_sm3();
    step_ms(1u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_FAULT_OFF, safety_ctrl_get_state());
    TEST_ASSERT_BITS(SAFETY_FAULT_INTERNAL, SAFETY_FAULT_INTERNAL, safety_ctrl_get_status().fault_flags);

    host_stubs_reset();
    boot_to_standby(&cfg);
    safety_ctrl_test_set_snap_tear(true);
    {
        const safety_status_t fb = safety_ctrl_get_status();
        TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_FAULT_OFF, fb.state);
        TEST_ASSERT_EQUAL_HEX32(SAFETY_FAULT_INTERNAL, fb.fault_flags);
    }
    safety_ctrl_test_set_snap_tear(false);

#if (SAFETY_CTRL_BOARD_REV_D != 0)
    /* Corrupt plausibility RAM_SM_3 in REV_D=1 */
    host_stubs_reset();
    g_stubs.revd_available = true;
    g_stubs.readback_on = true;
    reach_lv_on(&cfg);
    safety_ctrl_test_corrupt_plaus_sm3();
    step_ms(1u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_FAULT_OFF, safety_ctrl_get_state());
    TEST_ASSERT_BITS(SAFETY_FAULT_INTERNAL, SAFETY_FAULT_INTERNAL, safety_ctrl_get_status().fault_flags);
#endif

    /* Direct module corruption checks for 100% branch/MCDC */
    {
        program_flow_t pf;
        watchdog_gate_t wg;
        watchdog_eval_t ev;
        lv_sm_t sm;

        program_flow_init(&pf);
        pf.sig_sm3.inv ^= 1u;
        TEST_ASSERT_FALSE(program_flow_verify_and_reset(&pf));

        watchdog_gate_init(&wg, 0u);
        watchdog_gate_eval(&wg, &pf, 150u, SAFETY_STATE_SAFE_OFF, true, &ev);
        TEST_ASSERT_FALSE(ev.gate_ok);
        wg.grace_expired.inv ^= 1u;
        { const supervision_verdict_t v_ok = { 1u, 10u, SUPERVISION_PASS_ENC_TRUE, 0u, 0u }; watchdog_gate_record_verdict(&wg, &v_ok); watchdog_gate_record_verdict(&wg, NULL); }

        (void)lv_sm_init(&sm, &cfg, 0u);
        sm.state_sm3.inv ^= 1u;
        TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_FAULT_OFF, lv_sm_get_state(&sm));
        safety_sm3_write(&sm.state_sm3, 99u);
        TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_FAULT_OFF, lv_sm_get_state(&sm));
        sm.fault_flags_sm3.inv ^= 1u;
        TEST_ASSERT_EQUAL_HEX32(SAFETY_FAULT_INTERNAL, lv_sm_get_fault_flags(&sm));
    }
}

#if (SAFETY_CTRL_BOARD_REV_D != 0)
/* 16. Rev D diagnostics: FR-17 OV refusal, FR-19 revd_available never a bypass, plausibility settle + 100 ms debounce */
static void test_revd_ov_fault_and_plausibility(void)
{
    const safety_ctrl_cfg_t cfg = default_cfg();

    /* Rev D pin & divider constants (per KDI-1 rev D schematic; hardware lead, unverified) */
    TEST_ASSERT_EQUAL_UINT32(5u, REVD_OV_FAULT_GPIO_PIN);
    TEST_ASSERT_EQUAL_UINT32(5u, REVD_OV_FAULT_EXTI_LINE);
    TEST_ASSERT_EQUAL_UINT32(1u, REVD_OV_FAULT_ACTIVE_HIGH);
    TEST_ASSERT_EQUAL_UINT32(6u, REVD_LV_SENSE_GPIO_PIN);
    TEST_ASSERT_EQUAL_UINT32(3u, REVD_LV_SENSE_ADC_CHANNEL);
    TEST_ASSERT_EQUAL_UINT32(51u, REVD_LV_SENSE_GAIN_NUM);
    TEST_ASSERT_EQUAL_UINT32(1051u, REVD_LV_SENSE_GAIN_DEN);
    TEST_ASSERT_EQUAL_UINT32(1621u, REVD_LV_SENSE_SAMPLE_CYCLES_X2);

    /* WP2-FR-19(1): revd_available == false in STANDBY_LV_OFF refuses ENABLE without latching */
    g_stubs.revd_available = false;
    boot_to_standby(&cfg);
    TEST_ASSERT_TRUE(safety_ctrl_set_unlock(true, SAFETY_SRC_SERVICE_PORT));
    step_ms(1u);
    TEST_ASSERT_TRUE(safety_ctrl_request(SAFETY_REQ_ENABLE, SAFETY_SRC_SERVICE_PORT));
    step_ms(1u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_STANDBY_LV_OFF, safety_ctrl_get_state());
    TEST_ASSERT_EQUAL_UINT32(SAFETY_REFUSE_REVD_DIAG_UNAVAILABLE, safety_ctrl_get_status().last_refusal);
    TEST_ASSERT_EQUAL_HEX32(SAFETY_FAULT_NONE, safety_ctrl_get_status().fault_flags);
    TEST_ASSERT_FALSE(safety_ctrl_get_status().revd_available);

    /* WP2-FR-19(2a): revd_available goes false during LV_ENABLING -> latches FAULT_OFF */
    host_stubs_reset();
    boot_to_standby(&cfg);
    TEST_ASSERT_TRUE(safety_ctrl_set_unlock(true, SAFETY_SRC_SERVICE_PORT));
    step_ms(1u);
    TEST_ASSERT_TRUE(safety_ctrl_request(SAFETY_REQ_ENABLE, SAFETY_SRC_SERVICE_PORT));
    step_ms(1u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_LV_ENABLING, safety_ctrl_get_state());
    g_stubs.revd_available = false;
    step_ms(1u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_FAULT_OFF, safety_ctrl_get_state());
    TEST_ASSERT_BITS(SAFETY_FAULT_REVD_DIAG_UNAVAILABLE, SAFETY_FAULT_REVD_DIAG_UNAVAILABLE,
                     safety_ctrl_get_status().fault_flags);
    /* CLEAR_FAULT refused while revd_available is still false, accepted once restored */
    TEST_ASSERT_TRUE(safety_ctrl_clear_fault(SAFETY_SRC_SERVICE_PORT));
    step_ms(1u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_REFUSE_CAUSE_STILL_ACTIVE, safety_ctrl_get_status().last_refusal);
    g_stubs.revd_available = true;
    TEST_ASSERT_TRUE(safety_ctrl_clear_fault(SAFETY_SRC_SERVICE_PORT));
    step_ms(1u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_STANDBY_LV_OFF, safety_ctrl_get_state());

    /* WP2-FR-19(2b): revd_available goes false during LV_ON -> latches FAULT_OFF */
    host_stubs_reset();
    reach_lv_on(&cfg);
    g_stubs.revd_available = false;
    step_ms(1u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_FAULT_OFF, safety_ctrl_get_state());
    TEST_ASSERT_BITS(SAFETY_FAULT_REVD_DIAG_UNAVAILABLE, SAFETY_FAULT_REVD_DIAG_UNAVAILABLE,
                     safety_ctrl_get_status().fault_flags);

    /* WP2-FR-17(a): Explicit lv on while ov_fault_active or !ov_fault_io_ok is REFUSED at request (stays STANDBY) */
    host_stubs_reset();
    boot_to_standby(&cfg);
    TEST_ASSERT_TRUE(safety_ctrl_set_unlock(true, SAFETY_SRC_SERVICE_PORT));
    step_ms(1u);
    g_stubs.ov_fault_active = true;
    step_ms(1u); /* tick alone must NOT fault */
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_STANDBY_LV_OFF, safety_ctrl_get_state());
    TEST_ASSERT_TRUE(safety_ctrl_request(SAFETY_REQ_ENABLE, SAFETY_SRC_SERVICE_PORT));
    step_ms(1u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_STANDBY_LV_OFF, safety_ctrl_get_state());
    TEST_ASSERT_EQUAL_UINT32(SAFETY_REFUSE_OV_ACTIVE, safety_ctrl_get_status().last_refusal);

    g_stubs.ov_fault_active = false;
    g_stubs.ov_fault_io_ok = false;
    TEST_ASSERT_TRUE(safety_ctrl_request(SAFETY_REQ_ENABLE, SAFETY_SRC_SERVICE_PORT));
    step_ms(1u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_STANDBY_LV_OFF, safety_ctrl_get_state());
    TEST_ASSERT_EQUAL_UINT32(SAFETY_REFUSE_OV_ACTIVE, safety_ctrl_get_status().last_refusal);

    /* WP2-FR-17(b): OV fault while LV_ON -> FAULT_OFF; CLEAR_FAULT refused while OV active or revd unavail */
    host_stubs_reset();
    reach_lv_on(&cfg);
    g_stubs.ov_fault_active = true;
    step_ms(1u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_FAULT_OFF, safety_ctrl_get_state());
    TEST_ASSERT_BITS(SAFETY_FAULT_OV_HW, SAFETY_FAULT_OV_HW, safety_ctrl_get_status().fault_flags);
    TEST_ASSERT_TRUE(safety_ctrl_clear_fault(SAFETY_SRC_SERVICE_PORT));
    step_ms(1u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_REFUSE_CAUSE_STILL_ACTIVE, safety_ctrl_get_status().last_refusal);
    /* Also cover revd_available == false while OV_HW is latched */
    g_stubs.ov_fault_active = false;
    g_stubs.revd_available = false;
    TEST_ASSERT_TRUE(safety_ctrl_clear_fault(SAFETY_SRC_SERVICE_PORT));
    step_ms(1u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_REFUSE_CAUSE_STILL_ACTIVE, safety_ctrl_get_status().last_refusal);
    /* Restore & clear to STANDBY, then comparator trips again -> lv on MUST be refused */
    g_stubs.revd_available = true;
    TEST_ASSERT_TRUE(safety_ctrl_clear_fault(SAFETY_SRC_SERVICE_PORT));
    step_ms(1u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_STANDBY_LV_OFF, safety_ctrl_get_state());
    g_stubs.ov_fault_active = true;
    TEST_ASSERT_TRUE(safety_ctrl_request(SAFETY_REQ_ENABLE, SAFETY_SRC_SERVICE_PORT));
    step_ms(1u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_STANDBY_LV_OFF, safety_ctrl_get_state());
    TEST_ASSERT_EQUAL_UINT32(SAFETY_REFUSE_OV_ACTIVE, safety_ctrl_get_status().last_refusal);

    /* Ratio ON edge (+/-1 mV at VBAT=20000 mV): 16000 mV ON, 15999 mV INDETERMINATE -> fault at 501 ms */
    host_stubs_reset();
    reach_lv_on(&cfg);
    g_stubs.lv_out_mv = 16000u; /* 16000*5 = 80000 >= 20000*4 = 80000 -> ON */
    {
        uint32_t k = 0u;
        for (k = 0u; k < 12u; k++) {
            (void)send_verdict(true);
            feed_vbat(20000u, true);
            step_ms(50u); /* 600 ms > 500 ms -> stays LV_ON */
        }
        TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_LV_ON, safety_ctrl_get_state());
    }
    g_stubs.lv_out_mv = 15999u; /* 15999*5 = 79995 < 80000 -> INDETERMINATE */
    feed_vbat(20000u, true);
    step_ms(1u); /* t0 of persistence */
    {
        uint32_t k = 0u;
        for (k = 0u; k < 10u; k++) {
            (void)send_verdict(true);
            feed_vbat(20000u, true);
            step_ms(50u); /* 500 ms exact -> still LV_ON */
        }
        TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_LV_ON, safety_ctrl_get_state());
        step_ms(1u); /* 501 ms -> FAULT_OFF + LV_PLAUSIBILITY */
        TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_FAULT_OFF, safety_ctrl_get_state());
        TEST_ASSERT_FALSE(safety_ctrl_get_status().lv_commanded);
        TEST_ASSERT_BITS(SAFETY_FAULT_LV_PLAUSIBILITY, SAFETY_FAULT_LV_PLAUSIBILITY,
                         safety_ctrl_get_status().fault_flags);
    }

    /* Ratio OFF edge (+/-1 mV at VBAT=20000 mV) + blanking 499/500/501 ms + reset-only LV_STUCK_ON */
    host_stubs_reset();
    boot_to_standby(&cfg);
    g_stubs.lv_out_mv = 4000u; /* 4000*5 = 20000 <= 20000 -> OFF */
    {
        uint32_t k = 0u;
        for (k = 0u; k < 12u; k++) {
            (void)send_verdict(true);
            feed_vbat(20000u, true);
            step_ms(50u); /* 600 ms past blanking -> stays STANDBY_LV_OFF */
        }
        TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_STANDBY_LV_OFF, safety_ctrl_get_state());
    }
    /* Now 4001 mV (4001*5 = 20005 > 20000) after blanking -> immediate LV_STUCK_ON (reset-only) */
    g_stubs.lv_out_mv = 4001u;
    feed_vbat(20000u, true);
    step_ms(1u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_FAULT_OFF, safety_ctrl_get_state());
    TEST_ASSERT_BITS(SAFETY_FAULT_LV_STUCK_ON, SAFETY_FAULT_LV_STUCK_ON,
                     safety_ctrl_get_status().fault_flags);
    TEST_ASSERT_TRUE(safety_ctrl_clear_fault(SAFETY_SRC_SERVICE_PORT));
    step_ms(1u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_REFUSE_NON_CLEARABLE_FAULT, safety_ctrl_get_status().last_refusal);
    TEST_ASSERT_TRUE(safety_ctrl_request(SAFETY_REQ_ENABLE, SAFETY_SRC_SERVICE_PORT));
    step_ms(1u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_REFUSE_FAULT_LATCHED, safety_ctrl_get_status().last_refusal);

    /* WP2-FR-23: Valid samples with VBAT=10999 mV & lv_out=0 in STANDBY_LV_OFF for 2 s -> NO 0x800 latch */
    host_stubs_reset();
    boot_to_standby(&cfg);
    g_stubs.lv_out_mv = 0u;
    {
        uint32_t k = 0u;
        for (k = 0u; k < 40u; k++) {
            (void)send_verdict(true);
            feed_vbat(10999u, true);
            step_ms(50u); /* 2000 ms total (> 500 ms blanking + 500 ms persistence) */
        }
        TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_STANDBY_LV_OFF, safety_ctrl_get_state());
        TEST_ASSERT_EQUAL_HEX32(SAFETY_FAULT_NONE, safety_ctrl_get_status().fault_flags);
    }

    /* Stale LV sample (> 60 ms frozen lv_sample_seq) & invalid/IO-fail telemetry -> INDETERMINATE -> fault at 501 ms */
    host_stubs_reset();
    reach_lv_on(&cfg);
    g_stubs.lv_out_mv = 24000u;
    g_stubs.lv_out_valid = false;
    step_ms(1u);
    g_stubs.lv_out_valid = true;
    g_stubs.vbat_tel_valid = false; /* snapshot valid=false with lv_out_valid=true -> INDETERMINATE */
    step_ms(1u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_LV_ON, safety_ctrl_get_state()); /* held, not faulted yet */
    g_stubs.vbat_tel_valid = true;
    g_stubs.vbat_tel_ret = VBAT_TEL_ERR_NOT_READY;
    step_ms(1u);
    g_stubs.vbat_tel_ret = VBAT_TEL_OK;
    /* Freeze lv_sample_seq while advancing vbat_sample_seq -> lv_fresh becomes false after 60 ms */
    {
        uint32_t k = 0u;
        for (k = 0u; k < 13u; k++) {
            (void)send_verdict(true);
            g_stubs.vbat_mv = 24000u;
            g_stubs.vbat_valid = true;
            g_stubs.vbat_sample_seq++;
            /* lv_sample_seq intentionally NOT incremented */
            step_ms(50u);
        }
        TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_FAULT_OFF, safety_ctrl_get_state());
        TEST_ASSERT_BITS(SAFETY_FAULT_LV_PLAUSIBILITY, SAFETY_FAULT_LV_PLAUSIBILITY,
                         safety_ctrl_get_status().fault_flags);
    }

    /* RAM_SM_3 corruption on plaus_start_ms_sm3 in STANDBY_LV_OFF -> SAFETY_FAULT_INTERNAL */
    host_stubs_reset();
    boot_to_standby(&cfg);
    safety_ctrl_test_corrupt_plaus_sm3();
    step_ms(1u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_FAULT_OFF, safety_ctrl_get_state());
    TEST_ASSERT_BITS(SAFETY_FAULT_INTERNAL, SAFETY_FAULT_INTERNAL, safety_ctrl_get_status().fault_flags);
}

/* 18. Rev D LV_OUT_SENSE plausibility ratio rule (ask-exd4nw, DEV-007) — explicit boundary matrix */
static void test_revd_lv_ratio_plausibility(void)
{
    const safety_ctrl_cfg_t cfg = default_cfg();
    uint32_t k = 0u;
    uint32_t t_off = 0u;

    /* 1. ON edge: V_LV*5 == V_BAT*4 (16000 mV @ 20000 mV) stays LV_ON; -1 mV (15999 mV) faults at 501 ms */
    host_stubs_reset();
    reach_lv_on(&cfg);
    g_stubs.lv_out_mv = 16000u; /* 16000 * 5 = 80000 >= 20000 * 4 = 80000 -> ON */
    for (k = 0u; k < 12u; k++) {
        (void)send_verdict(true);
        feed_vbat(20000u, true);
        step_ms(50u);
    }
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_LV_ON, safety_ctrl_get_state());

    g_stubs.lv_out_mv = 15999u; /* 15999 * 5 = 79995 < 80000 -> INDETERMINATE */
    feed_vbat(20000u, true);
    step_ms(1u); /* persistence t0 */
    for (k = 0u; k < 10u; k++) {
        (void)send_verdict(true);
        feed_vbat(20000u, true);
        step_ms(50u); /* 500 ms exact */
    }
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_LV_ON, safety_ctrl_get_state());
    step_ms(1u); /* 501 ms -> FAULT_OFF, PD3 LOW */
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_FAULT_OFF, safety_ctrl_get_state());
    TEST_ASSERT_FALSE(safety_ctrl_get_status().lv_commanded);
    TEST_ASSERT_FALSE(g_stubs.lv_output_state);
    TEST_ASSERT_BITS(SAFETY_FAULT_LV_PLAUSIBILITY, SAFETY_FAULT_LV_PLAUSIBILITY,
                     safety_ctrl_get_status().fault_flags);

    /* 2. Indeterminate hold + recovery before 501 ms, and commanded-ON OFF persistence at 500/501 ms */
    host_stubs_reset();
    reach_lv_on(&cfg);
    g_stubs.lv_out_mv = 16000u;
    feed_vbat(20000u, true);
    step_ms(1u);
    g_stubs.lv_out_mv = 10000u; /* mid-band INDETERMINATE: 4000 < 10000 < 16000 */
    for (k = 0u; k < 8u; k++) {
        (void)send_verdict(true);
        feed_vbat(20000u, true);
        step_ms(50u); /* 400 ms <= 500 ms: holds last state, stays LV_ON */
    }
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_LV_ON, safety_ctrl_get_state());
    g_stubs.lv_out_mv = 16000u; /* ON again: resets persistence timer */
    feed_vbat(20000u, true);
    step_ms(1u);
    g_stubs.lv_out_mv = 4000u; /* OFF while commanded ON */
    feed_vbat(20000u, true);
    step_ms(1u); /* persistence t0 */
    for (k = 0u; k < 10u; k++) {
        (void)send_verdict(true);
        feed_vbat(20000u, true);
        step_ms(50u); /* 500 ms exact */
    }
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_LV_ON, safety_ctrl_get_state());
    step_ms(1u); /* 501 ms -> FAULT_OFF, PD3 LOW */
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_FAULT_OFF, safety_ctrl_get_state());
    TEST_ASSERT_FALSE(safety_ctrl_get_status().lv_commanded);
    TEST_ASSERT_FALSE(g_stubs.lv_output_state);
    TEST_ASSERT_BITS(SAFETY_FAULT_LV_PLAUSIBILITY, SAFETY_FAULT_LV_PLAUSIBILITY,
                     safety_ctrl_get_status().fault_flags);

    /* 3. OFF edge: V_LV*5 == V_BAT (4000 mV @ 20000 mV) OK; +1 mV (4001 mV) -> immediate LV_STUCK_ON */
    host_stubs_reset();
    boot_to_standby(&cfg);
    g_stubs.lv_out_mv = 4000u; /* 4000 * 5 = 20000 <= 20000 -> OFF */
    for (k = 0u; k < 12u; k++) {
        (void)send_verdict(true);
        feed_vbat(20000u, true);
        step_ms(50u); /* 600 ms past blanking */
    }
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_STANDBY_LV_OFF, safety_ctrl_get_state());
    g_stubs.lv_out_mv = 4001u; /* 4001 * 5 = 20005 > 20000 -> stuck-on */
    feed_vbat(20000u, true);
    step_ms(1u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_FAULT_OFF, safety_ctrl_get_state());
    TEST_ASSERT_FALSE(g_stubs.lv_output_state);
    TEST_ASSERT_BITS(SAFETY_FAULT_LV_STUCK_ON, SAFETY_FAULT_LV_STUCK_ON,
                     safety_ctrl_get_status().fault_flags);

    /* 4. OFF blanking at 499 / 500 / 501 ms (SAFETY_T_LV_OFF_BLANK_MS) + latch blocking ENABLE until reset */
    host_stubs_reset();
    reach_lv_on(&cfg);
    g_stubs.lv_out_mv = 20000u;
    g_stubs.inv_is_disabled = true;
    TEST_ASSERT_TRUE(safety_ctrl_request(SAFETY_REQ_DISABLE, SAFETY_SRC_SERVICE_PORT));
    step_ms(1u); /* LV_ON -> SHUTDOWN */
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_SHUTDOWN, safety_ctrl_get_state());
    feed_vbat(20000u, true);
    step_ms(1u); /* SHUTDOWN -> STANDBY_LV_OFF; PD3 goes LOW at t_off */
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_STANDBY_LV_OFF, safety_ctrl_get_state());
    TEST_ASSERT_FALSE(g_stubs.lv_output_state);
    t_off = g_stubs.now_ms;
    /* Keep V_LV = 20000 mV (stuck-on) through 499 ms and 500 ms */
    for (k = 0u; k < 9u; k++) {
        (void)send_verdict(true);
        feed_vbat(20000u, true);
        step_ms(50u); /* +450 ms */
    }
    (void)send_verdict(true);
    feed_vbat(20000u, true);
    step_ms(49u); /* +499 ms: blanked */
    TEST_ASSERT_EQUAL_UINT32(SAFETY_T_LV_OFF_BLANK_MS - 1u, (uint32_t)(g_stubs.now_ms - t_off));
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_STANDBY_LV_OFF, safety_ctrl_get_state());
    feed_vbat(20000u, true);
    step_ms(1u); /* +500 ms: still blanked */
    TEST_ASSERT_EQUAL_UINT32(SAFETY_T_LV_OFF_BLANK_MS, (uint32_t)(g_stubs.now_ms - t_off));
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_STANDBY_LV_OFF, safety_ctrl_get_state());
    feed_vbat(20000u, true);
    step_ms(1u); /* +501 ms: past blanking -> immediate LV_STUCK_ON */
    TEST_ASSERT_EQUAL_UINT32(SAFETY_T_LV_OFF_BLANK_MS + 1u, (uint32_t)(g_stubs.now_ms - t_off));
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_FAULT_OFF, safety_ctrl_get_state());
    TEST_ASSERT_FALSE(g_stubs.lv_output_state);
    TEST_ASSERT_BITS(SAFETY_FAULT_LV_STUCK_ON, SAFETY_FAULT_LV_STUCK_ON,
                     safety_ctrl_get_status().fault_flags);
    /* Reset-only latch blocks CLEAR_FAULT and ENABLE until reset */
    g_stubs.lv_out_mv = 0u;
    feed_vbat(20000u, true);
    TEST_ASSERT_TRUE(safety_ctrl_clear_fault(SAFETY_SRC_SERVICE_PORT));
    step_ms(1u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_FAULT_OFF, safety_ctrl_get_state());
    TEST_ASSERT_EQUAL_UINT32(SAFETY_REFUSE_NON_CLEARABLE_FAULT, safety_ctrl_get_status().last_refusal);
    TEST_ASSERT_TRUE(safety_ctrl_request(SAFETY_REQ_ENABLE, SAFETY_SRC_SERVICE_PORT));
    step_ms(1u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_FAULT_OFF, safety_ctrl_get_state());
    TEST_ASSERT_EQUAL_UINT32(SAFETY_REFUSE_FAULT_LATCHED, safety_ctrl_get_status().last_refusal);

    /* 5. Indeterminate persistence after blanking (500/501 ms -> LV_STUCK_ON) */
    host_stubs_reset();
    boot_to_standby(&cfg);
    g_stubs.lv_out_mv = 0u;
    for (k = 0u; k < 12u; k++) {
        (void)send_verdict(true);
        feed_vbat(20000u, true);
        step_ms(50u); /* past 500 ms blanking */
    }
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_STANDBY_LV_OFF, safety_ctrl_get_state());
    g_stubs.vbat_tel_valid = false; /* !valid -> INDETERMINATE */
    feed_vbat(20000u, true);
    step_ms(1u); /* persistence t0 */
    for (k = 0u; k < 10u; k++) {
        (void)send_verdict(true);
        feed_vbat(20000u, true);
        step_ms(50u); /* 500 ms exact */
    }
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_STANDBY_LV_OFF, safety_ctrl_get_state());
    step_ms(1u); /* 501 ms -> LV_STUCK_ON */
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_FAULT_OFF, safety_ctrl_get_state());
    TEST_ASSERT_BITS(SAFETY_FAULT_LV_STUCK_ON, SAFETY_FAULT_LV_STUCK_ON,
                     safety_ctrl_get_status().fault_flags);

    /* 6. WP2-FR-23 low-VBAT gate: valid 10999 mV / 0 mV in STANDBY_LV_OFF for 2 s -> NO 0x800;
     *    11000 mV boundary evaluated (2200 mV OK, 2201 mV -> immediate 0x800) */
    host_stubs_reset();
    boot_to_standby(&cfg);
    g_stubs.lv_out_mv = 0u;
    for (k = 0u; k < 40u; k++) {
        (void)send_verdict(true);
        feed_vbat(10999u, true);
        step_ms(50u); /* 2000 ms (2 s) with valid samples below 11000 mV */
    }
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_STANDBY_LV_OFF, safety_ctrl_get_state());
    TEST_ASSERT_EQUAL_HEX32(SAFETY_FAULT_NONE, safety_ctrl_get_status().fault_flags);

    /* Confirm 11000 mV boundary IS evaluated as OFF when V_LV = 2200 mV (2200*5 == 11000) */
    g_stubs.lv_out_mv = 2200u;
    for (k = 0u; k < 12u; k++) {
        (void)send_verdict(true);
        feed_vbat(11000u, true);
        step_ms(50u);
    }
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_STANDBY_LV_OFF, safety_ctrl_get_state());

    /* Confirm gate IS active at exact 11000 mV: 2201*5 = 11005 > 11000 -> immediate LV_STUCK_ON */
    host_stubs_reset();
    boot_to_standby(&cfg);
    g_stubs.lv_out_mv = 2200u;
    for (k = 0u; k < 12u; k++) {
        (void)send_verdict(true);
        feed_vbat(11000u, true);
        step_ms(50u);
    }
    g_stubs.lv_out_mv = 2201u;
    feed_vbat(11000u, true);
    step_ms(1u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_FAULT_OFF, safety_ctrl_get_state());
    TEST_ASSERT_BITS(SAFETY_FAULT_LV_STUCK_ON, SAFETY_FAULT_LV_STUCK_ON,
                     safety_ctrl_get_status().fault_flags);

    /* 7a. Telemetry not OK -> INDETERMINATE (500 ms OK, 501 ms FAULT_OFF) */
    host_stubs_reset();
    reach_lv_on(&cfg);
    g_stubs.vbat_tel_ret = VBAT_TEL_ERR_NOT_READY;
    feed_vbat(24000u, true);
    step_ms(1u);
    for (k = 0u; k < 10u; k++) {
        (void)send_verdict(true);
        feed_vbat(24000u, true);
        step_ms(50u);
    }
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_LV_ON, safety_ctrl_get_state());
    step_ms(1u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_FAULT_OFF, safety_ctrl_get_state());
    TEST_ASSERT_BITS(SAFETY_FAULT_LV_PLAUSIBILITY, SAFETY_FAULT_LV_PLAUSIBILITY,
                     safety_ctrl_get_status().fault_flags);

    /* 7b. Telemetry !valid -> INDETERMINATE (500 ms OK, 501 ms FAULT_OFF) */
    host_stubs_reset();
    reach_lv_on(&cfg);
    g_stubs.vbat_tel_valid = false;
    g_stubs.lv_out_valid = true;
    feed_vbat(24000u, true);
    step_ms(1u);
    for (k = 0u; k < 10u; k++) {
        (void)send_verdict(true);
        feed_vbat(24000u, true);
        step_ms(50u);
    }
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_LV_ON, safety_ctrl_get_state());
    step_ms(1u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_FAULT_OFF, safety_ctrl_get_state());
    TEST_ASSERT_BITS(SAFETY_FAULT_LV_PLAUSIBILITY, SAFETY_FAULT_LV_PLAUSIBILITY,
                     safety_ctrl_get_status().fault_flags);

    /* 7c. Telemetry !lv_out_valid -> INDETERMINATE (500 ms OK, 501 ms FAULT_OFF) */
    host_stubs_reset();
    reach_lv_on(&cfg);
    g_stubs.vbat_tel_valid = true;
    g_stubs.lv_out_valid = false;
    feed_vbat(24000u, true);
    step_ms(1u);
    for (k = 0u; k < 10u; k++) {
        (void)send_verdict(true);
        feed_vbat(24000u, true);
        step_ms(50u);
    }
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_LV_ON, safety_ctrl_get_state());
    step_ms(1u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_FAULT_OFF, safety_ctrl_get_state());
    TEST_ASSERT_BITS(SAFETY_FAULT_LV_PLAUSIBILITY, SAFETY_FAULT_LV_PLAUSIBILITY,
                     safety_ctrl_get_status().fault_flags);

    /* 7d. Stale telemetry sample_seq (> 60 ms frozen) -> INDETERMINATE (500 ms OK, 501 ms FAULT_OFF) */
    host_stubs_reset();
    reach_lv_on(&cfg);
    g_stubs.lv_out_mv = 24000u;
    (void)send_verdict(true);
    g_stubs.vbat_sample_seq++;
    step_ms(60u); /* 60 ms exact: still fresh */
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_LV_ON, safety_ctrl_get_state());
    (void)send_verdict(true);
    g_stubs.vbat_sample_seq++;
    step_ms(1u); /* 61 ms: stale -> INDETERMINATE persistence t0 */
    for (k = 0u; k < 10u; k++) {
        (void)send_verdict(true);
        g_stubs.vbat_sample_seq++;
        step_ms(50u); /* 500 ms exact */
    }
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_LV_ON, safety_ctrl_get_state());
    g_stubs.vbat_sample_seq++;
    step_ms(1u); /* 501 ms -> FAULT_OFF */
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_FAULT_OFF, safety_ctrl_get_state());
    TEST_ASSERT_BITS(SAFETY_FAULT_LV_PLAUSIBILITY, SAFETY_FAULT_LV_PLAUSIBILITY,
                     safety_ctrl_get_status().fault_flags);

    /* 8. t_off wrap across 0xFFFFFFFF: blanked at 499/500 ms, trips LV_STUCK_ON at 501 ms */
    host_stubs_reset();
    g_stubs.now_ms = 0xFFFFFF00u;
    reach_lv_on(&cfg);
    g_stubs.lv_out_mv = 20000u;
    g_stubs.inv_is_disabled = true;
    TEST_ASSERT_TRUE(safety_ctrl_request(SAFETY_REQ_DISABLE, SAFETY_SRC_SERVICE_PORT));
    step_ms(1u);
    feed_vbat(20000u, true);
    step_ms(1u); /* SHUTDOWN -> STANDBY_LV_OFF before 0xFFFFFFFF wrap */
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_STANDBY_LV_OFF, safety_ctrl_get_state());
    t_off = g_stubs.now_ms;
    TEST_ASSERT_TRUE(t_off > 0xFFFFFE00u);
    for (k = 0u; k < 9u; k++) {
        (void)send_verdict(true);
        feed_vbat(20000u, true);
        step_ms(50u); /* wraps across 0xFFFFFFFF -> 0x00000000 */
    }
    TEST_ASSERT_TRUE(g_stubs.now_ms < 0x00001000u);
    (void)send_verdict(true);
    feed_vbat(20000u, true);
    step_ms(49u); /* +499 ms post-wrap */
    TEST_ASSERT_EQUAL_UINT32(SAFETY_T_LV_OFF_BLANK_MS - 1u, (uint32_t)(g_stubs.now_ms - t_off));
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_STANDBY_LV_OFF, safety_ctrl_get_state());
    feed_vbat(20000u, true);
    step_ms(1u); /* +500 ms post-wrap */
    TEST_ASSERT_EQUAL_UINT32(SAFETY_T_LV_OFF_BLANK_MS, (uint32_t)(g_stubs.now_ms - t_off));
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_STANDBY_LV_OFF, safety_ctrl_get_state());
    feed_vbat(20000u, true);
    step_ms(1u); /* +501 ms post-wrap -> LV_STUCK_ON */
    TEST_ASSERT_EQUAL_UINT32(SAFETY_T_LV_OFF_BLANK_MS + 1u, (uint32_t)(g_stubs.now_ms - t_off));
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_FAULT_OFF, safety_ctrl_get_state());
    TEST_ASSERT_FALSE(g_stubs.lv_output_state);
    TEST_ASSERT_BITS(SAFETY_FAULT_LV_STUCK_ON, SAFETY_FAULT_LV_STUCK_ON,
                     safety_ctrl_get_status().fault_flags);
}
#endif

/* 17. Supervision one-time handle bind & per-cycle supervision_checkin_safety() */
static void test_supervision_bind_and_checkin(void)
{
    const safety_ctrl_cfg_t cfg = default_cfg();
    const supervision_handle_t invalid_h = { 0u };
    const supervision_handle_t valid_h = { 0x5A5AA5A5u };
    const supervision_handle_t other_h = { 0x11223344u };
    uint32_t seq1 = 0u;

    safety_ctrl_init(&cfg);

    /* Reject zero/invalid handle */
    TEST_ASSERT_EQUAL_UINT32(SAFETY_BIND_ERR_INVALID_HANDLE,
                             safety_ctrl_bind_supervision_handle(invalid_h));

    /* Reject bind after scheduler started */
    g_stubs.scheduler_started = true;
    TEST_ASSERT_EQUAL_UINT32(SAFETY_BIND_ERR_SCHEDULER_STARTED,
                             safety_ctrl_bind_supervision_handle(valid_h));
    g_stubs.scheduler_started = false;

    /* Unbound cycle: no check-in call, fail counter increments, LV SM unaffected */
    (void)send_verdict(true);
    step_ms(1u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_STANDBY_LV_OFF, safety_ctrl_get_state());
    TEST_ASSERT_EQUAL_UINT32(0u, g_stubs.sup_checkin_calls);
    TEST_ASSERT_EQUAL_UINT32(1u, safety_ctrl_get_status().supervision_checkin_fail_count);

    /* Bind once pre-scheduler -> OK; second bind -> ALREADY_BOUND */
    TEST_ASSERT_EQUAL_UINT32(SAFETY_BIND_OK,
                             safety_ctrl_bind_supervision_handle(valid_h));
    TEST_ASSERT_EQUAL_UINT32(SAFETY_BIND_ERR_ALREADY_BOUND,
                             safety_ctrl_bind_supervision_handle(other_h));

    /* Bound cycle: calls supervision_checkin_safety with monotonic seq & now_ms */
    g_stubs.scheduler_started = true;
    step_ms(1u);
    TEST_ASSERT_EQUAL_UINT32(1u, g_stubs.sup_checkin_calls);
    TEST_ASSERT_EQUAL_HEX32(valid_h.slot_token, g_stubs.sup_last_handle.slot_token);
    TEST_ASSERT_EQUAL_UINT32(g_stubs.now_ms, g_stubs.sup_last_ms);
    seq1 = g_stubs.sup_last_seq;
    TEST_ASSERT_EQUAL_UINT32(1u, safety_ctrl_get_status().supervision_checkin_fail_count);

    step_ms(1u);
    TEST_ASSERT_EQUAL_UINT32(2u, g_stubs.sup_checkin_calls);
    TEST_ASSERT_EQUAL_UINT32(seq1 + 1u, g_stubs.sup_last_seq);
    TEST_ASSERT_EQUAL_UINT32(1u, safety_ctrl_get_status().supervision_checkin_fail_count);

    /* Rejected check-in: increments fail counter, does NOT alter LV state machine */
    g_stubs.sup_checkin_ret = SUPERVISION_ERR_UNAUTHORIZED;
    step_ms(1u);
    TEST_ASSERT_EQUAL_UINT32(3u, g_stubs.sup_checkin_calls);
    TEST_ASSERT_EQUAL_UINT32(2u, safety_ctrl_get_status().supervision_checkin_fail_count);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_STANDBY_LV_OFF, safety_ctrl_get_state());
}


/* 19. WP2-FR-24: Same-cycle monitor queue full drain (kills mutant M1: drain only 1 verdict) */
static void test_monitor_queue_full_drain_fr24(void)
{
    const safety_ctrl_cfg_t cfg = default_cfg();
    uint32_t before_refreshes = 0u;

    /* Case A: [PASS, FAIL] in same cycle -> SUPERVISION latches and IWDG refresh is blocked */
    host_stubs_reset();
    reach_lv_on(&cfg);
    step_ms(50u); /* triggers a baseline refresh so next +50 ms is refresh-eligible */
    feed_vbat(24000u, true);
    before_refreshes = g_stubs.iwdg_refresh_calls;
    TEST_ASSERT_TRUE(send_verdict_at(true, g_stubs.now_ms + 50u));
    TEST_ASSERT_TRUE(send_verdict_at(false, g_stubs.now_ms + 50u));
    step_ms(50u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_FAULT_OFF, safety_ctrl_get_state());
    TEST_ASSERT_FALSE(safety_ctrl_get_status().lv_commanded);
    TEST_ASSERT_BITS(SAFETY_FAULT_SUPERVISION, SAFETY_FAULT_SUPERVISION,
                     safety_ctrl_get_status().fault_flags);
    TEST_ASSERT_EQUAL_UINT32(before_refreshes, g_stubs.iwdg_refresh_calls);

    /* Case B: [PASS, PASS, PASS, FAIL] (full depth-4 queue) -> SUPERVISION latches & IWDG blocked */
    host_stubs_reset();
    reach_lv_on(&cfg);
    step_ms(50u);
    feed_vbat(24000u, true);
    before_refreshes = g_stubs.iwdg_refresh_calls;
    TEST_ASSERT_TRUE(send_verdict_at(true, g_stubs.now_ms + 50u));
    TEST_ASSERT_TRUE(send_verdict_at(true, g_stubs.now_ms + 50u));
    TEST_ASSERT_TRUE(send_verdict_at(true, g_stubs.now_ms + 50u));
    TEST_ASSERT_TRUE(send_verdict_at(false, g_stubs.now_ms + 50u));
    step_ms(50u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_FAULT_OFF, safety_ctrl_get_state());
    TEST_ASSERT_FALSE(safety_ctrl_get_status().lv_commanded);
    TEST_ASSERT_BITS(SAFETY_FAULT_SUPERVISION, SAFETY_FAULT_SUPERVISION,
                     safety_ctrl_get_status().fault_flags);
    TEST_ASSERT_EQUAL_UINT32(before_refreshes, g_stubs.iwdg_refresh_calls);

    /* Case C: [FAIL, PASS] in same cycle -> FAIL sticky, SUPERVISION latches & IWDG blocked */
    host_stubs_reset();
    reach_lv_on(&cfg);
    step_ms(50u);
    feed_vbat(24000u, true);
    before_refreshes = g_stubs.iwdg_refresh_calls;
    TEST_ASSERT_TRUE(send_verdict_at(false, g_stubs.now_ms + 50u));
    TEST_ASSERT_TRUE(send_verdict_at(true, g_stubs.now_ms + 50u));
    step_ms(50u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_FAULT_OFF, safety_ctrl_get_state());
    TEST_ASSERT_FALSE(safety_ctrl_get_status().lv_commanded);
    TEST_ASSERT_BITS(SAFETY_FAULT_SUPERVISION, SAFETY_FAULT_SUPERVISION,
                     safety_ctrl_get_status().fault_flags);
    TEST_ASSERT_EQUAL_UINT32(before_refreshes, g_stubs.iwdg_refresh_calls);
}

/* Bounded-loop rule (Lead systemic ruling): seqlock reader retry bound
 * SAFETY_SNAPSHOT_MAX_RETRIES (safety_ctrl.h, ED-25). Consistent read on the last
 * allowed attempt is accepted; a read that never becomes consistent exhausts the
 * bound and returns the ED-25 fallback (FAULT_OFF, SAFETY_FAULT_INTERNAL,
 * lv_commanded = false). The attempt count pins the bound exactly. */
static void test_bounded_snapshot_retry_limit_minus_one_success(void)
{
    safety_ctrl_cfg_t cfg = default_cfg();
    safety_status_t st;

    host_stubs_reset();
    boot_to_standby(&cfg);
    safety_ctrl_test_set_snap_tear_left(3u); /* LIMIT - 1 torn attempts, literal so a bound change is caught */
    safety_ctrl_test_clear_snap_attempts();
    st = safety_ctrl_get_status();
    TEST_ASSERT_EQUAL_UINT32(4u, SAFETY_SNAPSHOT_MAX_RETRIES); /* pin the documented bound (ED-25) */
    TEST_ASSERT_EQUAL_UINT32(4u, safety_ctrl_test_snap_attempts());
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_STANDBY_LV_OFF, st.state);
    TEST_ASSERT_EQUAL_HEX32(0u, st.fault_flags & SAFETY_FAULT_INTERNAL);
    safety_ctrl_test_set_snap_tear_left(0u);
}

static void test_bounded_snapshot_retry_never_consistent(void)
{
    safety_ctrl_cfg_t cfg = default_cfg();
    safety_status_t st;

    host_stubs_reset();
    boot_to_standby(&cfg);
    safety_ctrl_test_set_snap_tear(true);
    safety_ctrl_test_clear_snap_attempts();
    st = safety_ctrl_get_status();
    safety_ctrl_test_set_snap_tear(false);
    TEST_ASSERT_EQUAL_UINT32(4u, SAFETY_SNAPSHOT_MAX_RETRIES); /* pin the documented bound (ED-25) */
    TEST_ASSERT_EQUAL_UINT32(4u, safety_ctrl_test_snap_attempts());
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_FAULT_OFF, st.state);
    TEST_ASSERT_EQUAL_HEX32(SAFETY_FAULT_INTERNAL, st.fault_flags);
    TEST_ASSERT_FALSE(st.lv_commanded);
}


/* WP2-L-01: Full 8-slot request queue with 7 REQ_ENABLE then REQ_DISABLE in slot 8 (ED-08) */
static void test_bounded_request_queue_drain_full_depth_l01(void)
{
    const safety_ctrl_cfg_t cfg = default_cfg();
    uint32_t k = 0u;

    host_stubs_reset();
    reach_lv_on(&cfg);
    TEST_ASSERT_EQUAL_UINT32(8u, SAFETY_CTRL_QUEUE_DEPTH);

    for (k = 0u; k < 7u; k++) {
        TEST_ASSERT_TRUE(safety_ctrl_request(SAFETY_REQ_ENABLE, SAFETY_SRC_SERVICE_PORT));
    }
    /* Slot 8 (last slot): deciding REQ_DISABLE must win in the SAME cycle (ED-08) */
    TEST_ASSERT_TRUE(safety_ctrl_request(SAFETY_REQ_DISABLE, SAFETY_SRC_SERVICE_PORT));
    /* Queue is now full at 8 slots; 9th push must be rejected */
    TEST_ASSERT_FALSE(safety_ctrl_request(SAFETY_REQ_ENABLE, SAFETY_SRC_SERVICE_PORT));

    feed_vbat(24000u, true);
    step_ms(1u);
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_SHUTDOWN, safety_ctrl_get_state());
    TEST_ASSERT_EQUAL_UINT32(1u, g_stubs.inv_send_disable_calls);
}

/* R-1 & R-2: Untorn snapshot read takes exactly 1 attempt (kills break-removal mutant)
 * and s_test_snap_attempts resets automatically at the start of each call. */
static void test_bounded_snapshot_untorn_single_attempt_r2(void)
{
    const safety_ctrl_cfg_t cfg = default_cfg();
    safety_status_t st;

    host_stubs_reset();
    boot_to_standby(&cfg);
    safety_ctrl_test_set_snap_tear(false);
    safety_ctrl_test_set_snap_tear_left(0u);

    st = safety_ctrl_get_status();
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_STANDBY_LV_OFF, st.state);
    TEST_ASSERT_EQUAL_UINT32(1u, safety_ctrl_test_snap_attempts());

    /* Second call without manual clear must still report 1 attempt (R-1 per-call reset) */
    st = safety_ctrl_get_status();
    TEST_ASSERT_EQUAL_UINT32(SAFETY_STATE_STANDBY_LV_OFF, st.state);
    TEST_ASSERT_EQUAL_UINT32(1u, safety_ctrl_test_snap_attempts());
}

int main(void)

{
    UNITY_BEGIN();
    RUN_TEST(test_pre_init_calls_ignored);
    RUN_TEST(test_ram_sm3_and_ed26_booleans);
    RUN_TEST(test_program_flow_and_bounds);
    RUN_TEST(test_lv_output_regs_and_verify);
    RUN_TEST(test_init_validation_and_pre_init_guards);
    RUN_TEST(test_startup_grace_ed22_and_ed28_expiry);
    RUN_TEST(test_monitor_ed04_and_ed27);
    RUN_TEST(test_selftest_startup_and_runtime);
    RUN_TEST(test_enable_guards_unlock_and_ed08_precedence);
    RUN_TEST(test_lifecycle_enabling_on_shutdown);
    RUN_TEST(test_vbat_debounce_and_stale);
    RUN_TEST(test_inv_fault_fault_off_matrix_and_gpio_sm0);
    RUN_TEST(test_fault_injection_ram_sm3_invalid_state_and_seqlock);
    RUN_TEST(test_direct_module_null_and_boundaries);
    RUN_TEST(test_tick_wraparound_all_timers);
    RUN_TEST(test_matrix_completeness_and_deep_faults);
    RUN_TEST(test_supervision_bind_and_checkin);
    RUN_TEST(test_monitor_queue_full_drain_fr24);
    RUN_TEST(test_bounded_snapshot_retry_limit_minus_one_success);
    RUN_TEST(test_bounded_snapshot_retry_never_consistent);
    RUN_TEST(test_bounded_request_queue_drain_full_depth_l01);
    RUN_TEST(test_bounded_snapshot_untorn_single_attempt_r2);
#if (SAFETY_CTRL_BOARD_REV_D != 0)
    RUN_TEST(test_revd_ov_fault_and_plausibility);
    RUN_TEST(test_revd_lv_ratio_plausibility);
#endif
    return UNITY_END();
}
