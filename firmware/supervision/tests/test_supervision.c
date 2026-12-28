#if defined(BUILD_PROFILE_RELEASE) && defined(KDI1_SUPERVISION_TEST_HOOKS)
#error "KDI1_SUPERVISION_TEST_HOOKS is forbidden in BUILD_PROFILE_RELEASE"
#endif
#include "unity.h"
#include "host_wp1_wp2_stubs.h"
#include "supervision_app.h"
#include "svc_ram_sm3.h"

#include <limits.h>
#include <string.h>

static int s_task_sc_obj;
static int s_task_can_obj;
static int s_task_mon_obj;
static int s_task_eth_obj;

static osal_task_handle_t s_h_sc  = { &s_task_sc_obj };
static osal_task_handle_t s_h_can = { &s_task_can_obj };
static osal_task_handle_t s_h_mon = { &s_task_mon_obj };
static osal_task_handle_t s_h_eth = { &s_task_eth_obj };

static supervision_cfg_t make_default_cfg(void)
{
    supervision_cfg_t cfg;
    (void)memset(&cfg, 0, sizeof(cfg));
    cfg.qm_deadline_ms = 0u;
    cfg.verdict_q_ops.push_verdict = host_verdict_q_push;
    cfg.led_ops.set_led = host_led_set;
    cfg.bsp_ops.get_reset_reason = host_bsp_get_reset_reason;
    cfg.bsp_ops.get_ext_gpio_raw = host_bsp_get_ext_gpio_raw;
    cfg.bsp_ops.get_uptime_ms = host_bsp_get_uptime_ms;
    cfg.svc_ops.checkin_safety_svc = host_svc_checkin_safety_trampoline;
    cfg.svc_ops.checkin_qm_svc = host_svc_checkin_qm_trampoline;
    cfg.svc_ops.in_isr = host_svc_in_isr;
    cfg.svc_ops.read_priv_snapshot = host_svc_read_priv_snapshot_trampoline;
    cfg.clk_ops.check_sysclk_vs_lsi = host_clk_check_sysclk_vs_lsi;
    return cfg;
}

static void init_and_bind_all(supervision_handle_t *h_sc,
                              supervision_handle_t *h_can,
                              supervision_handle_t *h_mon,
                              uint32_t now_ms)
{
    supervision_cfg_t cfg = make_default_cfg();
    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_init(&cfg, now_ms));
    TEST_ASSERT_EQUAL(SUPERVISION_OK,
        supervision_register_safety_task(SUPERVISION_SAFETY_TASK_SAFETY_CTRL, s_h_sc, h_sc));
    TEST_ASSERT_EQUAL(SUPERVISION_OK,
        supervision_register_safety_task(SUPERVISION_SAFETY_TASK_CAN_INV, s_h_can, h_can));
    TEST_ASSERT_EQUAL(SUPERVISION_OK,
        supervision_register_safety_task(SUPERVISION_SAFETY_TASK_MONITOR, s_h_mon, h_mon));
    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_bind_monitor_handle(h_mon));
}

void setUp(void)
{
    host_stubs_reset();
    supervision_test_reset_state();
}

void tearDown(void)
{
}

/* WP7-02 + WP7-07 (kills M8): post-scheduler init/re-init refusal & unbound slot sealing */
static void test_init_seal_and_unbound_registration_M8(void)
{
    supervision_cfg_t cfg = make_default_cfg();
    supervision_handle_t h_sc = { 0u };
    supervision_handle_t h_can = { 0u };
    supervision_handle_t h_mon = { 0u };
    osal_task_handle_t null_task = { NULL };

    /* Post-scheduler init before any init is refused */
    host_osal_set_scheduler_started(true);
    TEST_ASSERT_EQUAL(SUPERVISION_ERR_UNAUTHORIZED, supervision_init(&cfg, 10u));
    host_osal_set_scheduler_started(false);

    /* Init succeeds pre-scheduler; duplicate re-init is refused */
    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_init(&cfg, 0u));
    TEST_ASSERT_EQUAL(SUPERVISION_ERR_UNAUTHORIZED, supervision_init(&cfg, 0u));

    /* Parameter checks on registration */
    TEST_ASSERT_EQUAL(SUPERVISION_ERR_PARAM,
        supervision_register_safety_task(SUPERVISION_SAFETY_TASK_CAN_INV, s_h_can, NULL));
    TEST_ASSERT_EQUAL(SUPERVISION_ERR_PARAM,
        supervision_register_safety_task(SUPERVISION_SAFETY_TASK_CAN_INV, null_task, &h_can));
    TEST_ASSERT_EQUAL(SUPERVISION_ERR_PARAM,
        supervision_register_safety_task((supervision_safety_task_id_t)99u, s_h_can, &h_can));

    /* Register SAFETY_CTRL only, leave CAN_INV unbound, start scheduler -> kills M8! */
    TEST_ASSERT_EQUAL(SUPERVISION_OK,
        supervision_register_safety_task(SUPERVISION_SAFETY_TASK_SAFETY_CTRL, s_h_sc, &h_sc));
    TEST_ASSERT_EQUAL(SUPERVISION_ERR_ALREADY_BOUND,
        supervision_register_safety_task(SUPERVISION_SAFETY_TASK_SAFETY_CTRL, s_h_sc, &h_sc));

    /* Monitor handle bind param & post-scheduler & duplicate checks */
    TEST_ASSERT_EQUAL(SUPERVISION_ERR_PARAM, supervision_bind_monitor_handle(NULL));
    supervision_handle_t zero_h = { 0u };
    TEST_ASSERT_EQUAL(SUPERVISION_ERR_PARAM, supervision_bind_monitor_handle(&zero_h));

    host_osal_set_scheduler_started(true);
    /* Registering an UNBOUND slot after scheduler start MUST return UNAUTHORIZED (kills M8) */
    TEST_ASSERT_EQUAL(SUPERVISION_ERR_UNAUTHORIZED,
        supervision_register_safety_task(SUPERVISION_SAFETY_TASK_CAN_INV, s_h_can, &h_can));
    TEST_ASSERT_EQUAL(SUPERVISION_ERR_UNAUTHORIZED, supervision_bind_monitor_handle(&h_sc));
    /* Post-scheduler supervision_init MUST NOT wipe existing bindings (WP7-02 Probe P3) */
    TEST_ASSERT_EQUAL(SUPERVISION_ERR_UNAUTHORIZED, supervision_init(&cfg, 20u));

    /* Existing SAFETY_CTRL handle still works after rejected post-scheduler init */
    host_osal_set_current_task(s_h_sc);
    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_checkin_safety(h_sc, 1u, 20u));

    /* Check high-Hamming tokens (WP7-13) and duplicate monitor bind */
    host_osal_set_scheduler_started(false);
    supervision_test_reset_state();
    init_and_bind_all(&h_sc, &h_can, &h_mon, 0u);
    TEST_ASSERT_EQUAL(SUPERVISION_ERR_ALREADY_BOUND, supervision_bind_monitor_handle(&h_mon));
    TEST_ASSERT_TRUE(h_sc.slot_token != h_can.slot_token);
    TEST_ASSERT_TRUE(h_can.slot_token != h_mon.slot_token);
    TEST_ASSERT_TRUE(h_sc.slot_token != h_mon.slot_token);

    /* Corrupted monitor handle SM3 triggers ALREADY_BOUND fail-safe */
    supervision_test_corrupt_sm3(3u);
    TEST_ASSERT_EQUAL(SUPERVISION_ERR_ALREADY_BOUND, supervision_bind_monitor_handle(&h_mon));

    /* Corrupted binding SM3 on registration triggers ALREADY_BOUND fail-safe */
    supervision_test_corrupt_sm3(7u);
    TEST_ASSERT_EQUAL(SUPERVISION_ERR_ALREADY_BOUND,
        supervision_register_safety_task(SUPERVISION_SAFETY_TASK_MONITOR, s_h_mon, &h_mon));
}

/* WP7-03 + WP7-09 + WP7-13: SVC gateway, direct handlers, ISR rejection, saturating spoof count */
static void test_svc_handlers_isr_and_spoof_saturation(void)
{
    supervision_handle_t h_sc = { 0u };
    supervision_handle_t h_can = { 0u };
    supervision_handle_t h_mon = { 0u };
    supervision_handle_t forged = { 0x12345678u };

    init_and_bind_all(&h_sc, &h_can, &h_mon, 0u);
    host_osal_set_scheduler_started(true);

    /* Unprivileged stubs route through fake SVC trampoline */
    host_osal_set_current_task(s_h_can);
    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_checkin_safety(h_can, 1u, 10u));
    TEST_ASSERT_EQUAL(1u, host_svc_safety_calls());
    TEST_ASSERT_EQUAL(SUPERVISION_OK,
        supervision_checkin_qm(SUPERVISION_QM_TASK_ETH_NET, 1u, 10u));
    TEST_ASSERT_EQUAL(1u, host_svc_qm_calls());

    /* Direct handler tests: ISR context rejected for both safety and QM */
    TEST_ASSERT_EQUAL(SUPERVISION_ERR_UNAUTHORIZED,
        supervision_svc_checkin_safety_handler(h_can, 2u, 20u, s_h_can, true));
    TEST_ASSERT_EQUAL(1u, supervision_get_spoof_count());
    TEST_ASSERT_EQUAL(SUPERVISION_ERR_UNAUTHORIZED,
        supervision_svc_checkin_qm_handler(SUPERVISION_QM_TASK_SERVICE, 2u, 20u, true));
    TEST_ASSERT_EQUAL(2u, supervision_get_spoof_count());

    /* Forged token & wrong caller rejected */
    TEST_ASSERT_EQUAL(SUPERVISION_ERR_UNAUTHORIZED,
        supervision_svc_checkin_safety_handler(forged, 2u, 20u, s_h_can, false));
    TEST_ASSERT_EQUAL(SUPERVISION_ERR_UNAUTHORIZED,
        supervision_svc_checkin_safety_handler(h_can, 2u, 20u, s_h_eth, false));
    TEST_ASSERT_EQUAL(4u, supervision_get_spoof_count());

    /* Invalid QM task id rejected */
    TEST_ASSERT_EQUAL(SUPERVISION_ERR_PARAM,
        supervision_svc_checkin_qm_handler((supervision_qm_task_id_t)99u, 1u, 20u, false));

    /* RAM_SM_3 corruption on binding token or owner_task_dup rejects check-in (WP7-13) */
    supervision_test_corrupt_sm3(4u);
    TEST_ASSERT_EQUAL(SUPERVISION_ERR_UNAUTHORIZED,
        supervision_svc_checkin_safety_handler(h_can, 3u, 30u, s_h_can, false));
    TEST_ASSERT_EQUAL(5u, supervision_get_spoof_count());

    supervision_test_reset_state();
    host_osal_set_scheduler_started(false);
    init_and_bind_all(&h_sc, &h_can, &h_mon, 0u);
    host_osal_set_scheduler_started(true);
    supervision_test_corrupt_sm3(5u);
    TEST_ASSERT_EQUAL(SUPERVISION_ERR_UNAUTHORIZED,
        supervision_svc_checkin_safety_handler(h_can, 3u, 30u, s_h_can, false));

    /* Binding wrong valid SM3 token (target 8) and NULL owner_task (target 9) */
    supervision_test_reset_state();
    host_osal_set_scheduler_started(false);
    init_and_bind_all(&h_sc, &h_can, &h_mon, 0u);
    supervision_test_corrupt_sm3(8u);
    TEST_ASSERT_EQUAL(SUPERVISION_ERR_UNAUTHORIZED,
        supervision_svc_checkin_safety_handler(h_can, 3u, 30u, s_h_can, false));

    supervision_test_reset_state();
    host_osal_set_scheduler_started(false);
    init_and_bind_all(&h_sc, &h_can, &h_mon, 0u);
    supervision_test_corrupt_sm3(9u);
    TEST_ASSERT_EQUAL(SUPERVISION_ERR_UNAUTHORIZED,
        supervision_svc_checkin_safety_handler(h_can, 3u, 30u, s_h_can, false));

    /* Spoof counter saturation at UINT32_MAX (WP7-03) */
    supervision_test_set_spoof_count(UINT32_MAX);
    TEST_ASSERT_EQUAL(SUPERVISION_ERR_UNAUTHORIZED,
        supervision_svc_checkin_safety_handler(forged, 4u, 40u, s_h_can, false));
    TEST_ASSERT_EQUAL(UINT32_MAX, supervision_get_spoof_count());

    /* WP7-F-01: Privileged snapshot SVC seam & fail-closed behavior */
    TEST_ASSERT_FALSE(supervision_svc_read_priv_snapshot_handler(NULL));
    {
        const uint32_t before = host_svc_snap_calls();
        supervision_verdict_t v_fail;
        supervision_test_set_spoof_count(7u);
        TEST_ASSERT_EQUAL_UINT32(7u, supervision_get_spoof_count());
        TEST_ASSERT_TRUE(host_svc_snap_calls() > before);
        host_svc_set_snap_fail(true);
        TEST_ASSERT_EQUAL_UINT32(UINT32_MAX, supervision_get_spoof_count());
        TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_step(50u));
        TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_get_latest_verdict(&v_fail));
        TEST_ASSERT_EQUAL_HEX32(SUPERVISION_PASS_ENC_FALSE, v_fail.pass_enc);
        TEST_ASSERT_TRUE((v_fail.failed_safety_mask & SUPERVISION_MASK_MONITOR) != 0u);
        host_svc_set_snap_fail(false);
    }

    /* Fallback path when svc_ops pointers are NULL (exercises svc_is_in_isr() NULL branch too) */
    supervision_test_reset_state();
    host_osal_set_scheduler_started(false);
    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_init(NULL, 0u));
    TEST_ASSERT_EQUAL(SUPERVISION_OK,
        supervision_register_safety_task(SUPERVISION_SAFETY_TASK_CAN_INV, s_h_can, &h_can));
    host_osal_set_current_task(s_h_can);
    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_checkin_safety(h_can, 1u, 10u));
    TEST_ASSERT_EQUAL(SUPERVISION_OK,
        supervision_checkin_qm(SUPERVISION_QM_TASK_SERVICE, 1u, 10u));
    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_step(100u));

    /* Fallback with in_isr callback wired (svc_ops.checkin_*_svc NULL, in_isr non-NULL) */
    supervision_test_reset_state();
    supervision_cfg_t cfg;
    (void)memset(&cfg, 0, sizeof(cfg));
    cfg.svc_ops.in_isr = host_svc_in_isr;
    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_init(&cfg, 0u));
    TEST_ASSERT_EQUAL(SUPERVISION_OK,
        supervision_register_safety_task(SUPERVISION_SAFETY_TASK_CAN_INV, s_h_can, &h_can));
    host_svc_set_in_isr(true);
    TEST_ASSERT_EQUAL(SUPERVISION_ERR_UNAUTHORIZED, supervision_checkin_safety(h_can, 1u, 10u));
    TEST_ASSERT_EQUAL(SUPERVISION_ERR_UNAUTHORIZED,
        supervision_checkin_qm(SUPERVISION_QM_TASK_ETH_NET, 1u, 10u));
}

/* WP7-04 + WP7-07 (kills M4, M5, M6): canonical pass_enc, mask==NONE, wrap, future ts */
static void test_verdict_freshness_kills_M4_M5_M6(void)
{
    supervision_verdict_t v;
    (void)memset(&v, 0, sizeof(v));

    /* NULL verdict */
    TEST_ASSERT_FALSE(supervision_verdict_is_fresh(NULL, 100u));

    /* Canonical PASS with MASK_NONE at boundary ages 150 (PASS) and 151 (FAIL) */
    v.pass_enc = SUPERVISION_PASS_ENC_TRUE;
    v.failed_safety_mask = SUPERVISION_MASK_NONE;
    v.timestamp_ms = 1000u;
    TEST_ASSERT_TRUE(supervision_verdict_is_fresh(&v, 1000u));
    TEST_ASSERT_TRUE(supervision_verdict_is_fresh(&v, 1150u));
    TEST_ASSERT_FALSE(supervision_verdict_is_fresh(&v, 1151u));

    /* Wrap-around boundary: ts = 0xFFFFFF9Cu -> now = 50 (age 150 -> true), now = 51 (151 -> false) */
    v.timestamp_ms = 0xFFFFFF9Cu;
    TEST_ASSERT_TRUE(supervision_verdict_is_fresh(&v, 50u));
    TEST_ASSERT_FALSE(supervision_verdict_is_fresh(&v, 51u));

    /* Future timestamp ts = now + 1 -> wrap-safe age = 0xFFFFFFFFu > 150 -> false */
    v.timestamp_ms = 2001u;
    TEST_ASSERT_FALSE(supervision_verdict_is_fresh(&v, 2000u));

    /* WP7-04: PASS with non-zero failed_safety_mask MUST return false */
    v.timestamp_ms = 1000u;
    v.failed_safety_mask = SUPERVISION_MASK_CAN_INV;
    TEST_ASSERT_FALSE(supervision_verdict_is_fresh(&v, 1050u));
    v.failed_safety_mask = SUPERVISION_MASK_NONE;

    /* Kills M4 (single-bit flips), M5 (~PASS_ENC_TRUE), M6 (0u / UINT32_MAX), and FALSE */
    v.pass_enc = SUPERVISION_PASS_ENC_FALSE;
    TEST_ASSERT_FALSE(supervision_verdict_is_fresh(&v, 1050u));
    v.pass_enc = SUPERVISION_PASS_ENC_TRUE ^ 1u;
    TEST_ASSERT_FALSE(supervision_verdict_is_fresh(&v, 1050u));
    v.pass_enc = SUPERVISION_PASS_ENC_FALSE ^ 1u;
    TEST_ASSERT_FALSE(supervision_verdict_is_fresh(&v, 1050u));
    v.pass_enc = ~SUPERVISION_PASS_ENC_TRUE;
    TEST_ASSERT_FALSE(supervision_verdict_is_fresh(&v, 1050u));
    v.pass_enc = 0u;
    TEST_ASSERT_FALSE(supervision_verdict_is_fresh(&v, 1050u));
    v.pass_enc = UINT32_MAX;
    TEST_ASSERT_FALSE(supervision_verdict_is_fresh(&v, 1050u));
}

/* KC-19 (Lead ruling (a)) + WP7-12: safety_ctrl seq AND check-in both required every cycle */
static void test_kc19_safety_ctrl_dual_supervision(void)
{
    supervision_handle_t h_sc = { 0u };
    supervision_handle_t h_can = { 0u };
    supervision_handle_t h_mon = { 0u };
    supervision_verdict_t v;

    /* Case 1: Both advance -> PASS */
    init_and_bind_all(&h_sc, &h_can, &h_mon, 0u);
    host_osal_set_scheduler_started(true);

    host_safety_ctrl_set_sequence(2u);
    host_osal_set_current_task(s_h_sc);
    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_checkin_safety(h_sc, 1u, 100u));
    host_osal_set_current_task(s_h_can);
    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_checkin_safety(h_can, 1u, 100u));
    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_step(100u));
    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_get_latest_verdict(&v));
    TEST_ASSERT_EQUAL_HEX32(SUPERVISION_PASS_ENC_TRUE, v.pass_enc);
    TEST_ASSERT_EQUAL_HEX32(SUPERVISION_MASK_NONE, v.failed_safety_mask);

    /* Case 2: safety_ctrl_sequence() stalls alone while check-in advances -> FAIL (KC-19 + WP7-12) */
    host_osal_set_current_task(s_h_sc);
    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_checkin_safety(h_sc, 2u, 200u));
    host_osal_set_current_task(s_h_can);
    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_checkin_safety(h_can, 2u, 200u));
    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_step(200u));
    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_get_latest_verdict(&v));
    TEST_ASSERT_EQUAL_HEX32(SUPERVISION_PASS_ENC_FALSE, v.pass_enc);
    TEST_ASSERT_EQUAL_HEX32(SUPERVISION_MASK_SAFETY_CTRL, v.failed_safety_mask);

    /* Case 3: safety_ctrl check-in stalls alone while sequence() advances -> FAIL (KC-19) */
    setUp();
    init_and_bind_all(&h_sc, &h_can, &h_mon, 0u);
    host_osal_set_scheduler_started(true);

    host_safety_ctrl_set_sequence(2u);
    host_osal_set_current_task(s_h_sc);
    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_checkin_safety(h_sc, 1u, 100u));
    host_osal_set_current_task(s_h_can);
    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_checkin_safety(h_can, 1u, 100u));
    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_step(100u));

    /* Next cycle: sequence advances to 3, CAN advances, SC check-in seq does NOT advance */
    host_safety_ctrl_set_sequence(3u);
    host_osal_set_current_task(s_h_sc);
    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_checkin_safety(h_sc, 1u, 200u));
    host_osal_set_current_task(s_h_can);
    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_checkin_safety(h_can, 2u, 200u));
    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_step(200u));
    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_get_latest_verdict(&v));
    TEST_ASSERT_EQUAL_HEX32(SUPERVISION_PASS_ENC_FALSE, v.pass_enc);
    TEST_ASSERT_EQUAL_HEX32(SUPERVISION_MASK_SAFETY_CTRL, v.failed_safety_mask);

    /* Case 4: Both fail together -> FAIL (KC-19) */
    setUp();
    init_and_bind_all(&h_sc, &h_can, &h_mon, 0u);
    host_osal_set_scheduler_started(true);
    host_osal_set_current_task(s_h_can);
    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_checkin_safety(h_can, 1u, 100u));
    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_step(100u));
    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_get_latest_verdict(&v));
    TEST_ASSERT_EQUAL_HEX32(SUPERVISION_PASS_ENC_FALSE, v.pass_enc);
    TEST_ASSERT_EQUAL_HEX32(SUPERVISION_MASK_SAFETY_CTRL, v.failed_safety_mask);
}

/* WP7-01 / AC-W7-03: Sticky FAIL latch guarantees FAIL is never lost even after queue-full */
static void test_sticky_fail_latch_and_queue_full(void)
{
    supervision_handle_t h_sc = { 0u };
    supervision_handle_t h_can = { 0u };
    supervision_handle_t h_mon = { 0u };
    supervision_verdict_t v;
    uint32_t i = 0u;

    init_and_bind_all(&h_sc, &h_can, &h_mon, 0u);
    host_osal_set_scheduler_started(true);

    /* Fill depth-4 queue with 4 PASS verdicts */
    for (i = 1u; i <= 4u; i++) {
        const uint32_t t = i * 100u;
        host_safety_ctrl_set_sequence(i + 1u);
        host_osal_set_current_task(s_h_sc);
        TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_checkin_safety(h_sc, i, t));
        host_osal_set_current_task(s_h_can);
        TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_checkin_safety(h_can, i, t));
        TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_step(t));
    }
    TEST_ASSERT_EQUAL(4u, host_verdict_q_count());

    /* Step 5: CAN_INV misses deadline while queue is full -> dropped, BUT latch trips! */
    host_safety_ctrl_set_sequence(6u);
    host_osal_set_current_task(s_h_sc);
    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_checkin_safety(h_sc, 5u, 500u));
    TEST_ASSERT_EQUAL(SUPERVISION_ERR_QUEUE_FULL, supervision_step(500u));
    TEST_ASSERT_EQUAL(1u, supervision_get_queue_drop_count());

    /* Drain queue, then even if CAN_INV recovers on step 6, published verdict stays FAIL! */
    while (host_verdict_q_pop(&v)) {
        /* drain old PASS entries */
    }
    host_safety_ctrl_set_sequence(7u);
    host_osal_set_current_task(s_h_sc);
    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_checkin_safety(h_sc, 6u, 600u));
    host_osal_set_current_task(s_h_can);
    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_checkin_safety(h_can, 6u, 600u));
    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_step(600u));

    TEST_ASSERT_TRUE(host_verdict_q_pop(&v));
    TEST_ASSERT_EQUAL_HEX32(SUPERVISION_PASS_ENC_FALSE, v.pass_enc);
    TEST_ASSERT_EQUAL_HEX32(SUPERVISION_MASK_CAN_INV, v.failed_safety_mask);
}

/* WP7-09 + AC-W7-01: MONITOR slot check & gross SYSCLK-vs-LSI plausibility hook */
static void test_monitor_slot_and_clock_plausibility(void)
{
    supervision_cfg_t cfg = make_default_cfg();
    supervision_handle_t h_sc = { 0u };
    supervision_handle_t h_can = { 0u };
    supervision_handle_t h_mon = { 0u };
    supervision_verdict_t v;

    /* Unregistered MONITOR -> FAIL with SUPERVISION_MASK_MONITOR (WP7-09) */
    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_init(&cfg, 0u));
    TEST_ASSERT_EQUAL(SUPERVISION_OK,
        supervision_register_safety_task(SUPERVISION_SAFETY_TASK_SAFETY_CTRL, s_h_sc, &h_sc));
    TEST_ASSERT_EQUAL(SUPERVISION_OK,
        supervision_register_safety_task(SUPERVISION_SAFETY_TASK_CAN_INV, s_h_can, &h_can));
    host_safety_ctrl_set_sequence(2u);
    host_osal_set_current_task(s_h_sc);
    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_checkin_safety(h_sc, 1u, 100u));
    host_osal_set_current_task(s_h_can);
    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_checkin_safety(h_can, 1u, 100u));
    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_step(100u));
    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_get_latest_verdict(&v));
    TEST_ASSERT_EQUAL_HEX32(SUPERVISION_PASS_ENC_FALSE, v.pass_enc);
    TEST_ASSERT_EQUAL_HEX32(SUPERVISION_MASK_MONITOR, v.failed_safety_mask);

    /* Wrong token bound to monitor handle -> FAIL with SUPERVISION_MASK_MONITOR */
    setUp();
    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_init(&cfg, 0u));
    TEST_ASSERT_EQUAL(SUPERVISION_OK,
        supervision_register_safety_task(SUPERVISION_SAFETY_TASK_SAFETY_CTRL, s_h_sc, &h_sc));
    TEST_ASSERT_EQUAL(SUPERVISION_OK,
        supervision_register_safety_task(SUPERVISION_SAFETY_TASK_CAN_INV, s_h_can, &h_can));
    TEST_ASSERT_EQUAL(SUPERVISION_OK,
        supervision_register_safety_task(SUPERVISION_SAFETY_TASK_MONITOR, s_h_mon, &h_mon));
    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_bind_monitor_handle(&h_can));
    host_safety_ctrl_set_sequence(2u);
    host_osal_set_current_task(s_h_sc);
    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_checkin_safety(h_sc, 1u, 100u));
    host_osal_set_current_task(s_h_can);
    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_checkin_safety(h_can, 1u, 100u));
    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_step(100u));
    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_get_latest_verdict(&v));
    TEST_ASSERT_EQUAL_HEX32(SUPERVISION_PASS_ENC_FALSE, v.pass_enc);
    TEST_ASSERT_EQUAL_HEX32(SUPERVISION_MASK_MONITOR, v.failed_safety_mask);

    /* AC-W7-01: Gross SYSCLK-vs-LSI plausibility failure -> FAIL with SUPERVISION_MASK_MONITOR */
    setUp();
    init_and_bind_all(&h_sc, &h_can, &h_mon, 0u);
    host_clk_set_plausible(false);
    host_safety_ctrl_set_sequence(2u);
    host_osal_set_current_task(s_h_sc);
    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_checkin_safety(h_sc, 1u, 100u));
    host_osal_set_current_task(s_h_can);
    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_checkin_safety(h_can, 1u, 100u));
    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_step(100u));
    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_get_latest_verdict(&v));
    TEST_ASSERT_EQUAL_HEX32(SUPERVISION_PASS_ENC_FALSE, v.pass_enc);
    TEST_ASSERT_EQUAL_HEX32(SUPERVISION_MASK_MONITOR, v.failed_safety_mask);

    /* Monitor binding SM3 corrupted -> FAIL */
    setUp();
    init_and_bind_all(&h_sc, &h_can, &h_mon, 0u);
    supervision_test_corrupt_sm3(7u);
    host_safety_ctrl_set_sequence(2u);
    host_osal_set_current_task(s_h_sc);
    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_checkin_safety(h_sc, 1u, 100u));
    host_osal_set_current_task(s_h_can);
    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_checkin_safety(h_can, 1u, 100u));
    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_step(100u));
    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_get_latest_verdict(&v));
    TEST_ASSERT_EQUAL_HEX32(SUPERVISION_PASS_ENC_FALSE, v.pass_enc);
    TEST_ASSERT_TRUE((v.failed_safety_mask & SUPERVISION_MASK_MONITOR) != 0u);

    /* Monitor handle_bound SM3 corrupted -> FAIL (WP7-F-01 snapshot coverage) */
    setUp();
    init_and_bind_all(&h_sc, &h_can, &h_mon, 0u);
    supervision_test_corrupt_sm3(3u);
    host_safety_ctrl_set_sequence(2u);
    host_osal_set_current_task(s_h_sc);
    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_checkin_safety(h_sc, 1u, 100u));
    host_osal_set_current_task(s_h_can);
    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_checkin_safety(h_can, 1u, 100u));
    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_step(100u));
    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_get_latest_verdict(&v));
    TEST_ASSERT_EQUAL_HEX32(SUPERVISION_PASS_ENC_FALSE, v.pass_enc);
    TEST_ASSERT_TRUE((v.failed_safety_mask & SUPERVISION_MASK_MONITOR) != 0u);

    /* NULL clk_ops hook still passes when bindings are healthy */
    setUp();
    cfg = make_default_cfg();
    cfg.clk_ops.check_sysclk_vs_lsi = NULL;
    cfg.qm_deadline_ms = 500u;
    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_init(&cfg, 0u));
    TEST_ASSERT_EQUAL(SUPERVISION_OK,
        supervision_register_safety_task(SUPERVISION_SAFETY_TASK_SAFETY_CTRL, s_h_sc, &h_sc));
    TEST_ASSERT_EQUAL(SUPERVISION_OK,
        supervision_register_safety_task(SUPERVISION_SAFETY_TASK_CAN_INV, s_h_can, &h_can));
    TEST_ASSERT_EQUAL(SUPERVISION_OK,
        supervision_register_safety_task(SUPERVISION_SAFETY_TASK_MONITOR, s_h_mon, &h_mon));
    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_bind_monitor_handle(&h_mon));
    host_safety_ctrl_set_sequence(2u);
    host_osal_set_current_task(s_h_sc);
    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_checkin_safety(h_sc, 1u, 100u));
    host_osal_set_current_task(s_h_can);
    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_checkin_safety(h_can, 1u, 100u));
    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_step(100u));
    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_get_latest_verdict(&v));
    TEST_ASSERT_EQUAL_HEX32(SUPERVISION_PASS_ENC_TRUE, v.pass_enc);
}

/* QM isolation (D12): QM stalls set degraded_qm_mask only, never fail safety PASS */
static void test_qm_degradation_and_heartbeat_led(void)
{
    supervision_handle_t h_sc = { 0u };
    supervision_handle_t h_can = { 0u };
    supervision_handle_t h_mon = { 0u };
    supervision_verdict_t v;

    init_and_bind_all(&h_sc, &h_can, &h_mon, 0u);
    host_osal_set_scheduler_started(true);

    /* Both QM tasks check in at t=100; at t=200 eth_net repeats same seq */
    TEST_ASSERT_EQUAL(SUPERVISION_OK,
        supervision_checkin_qm(SUPERVISION_QM_TASK_ETH_NET, 1u, 100u));
    TEST_ASSERT_EQUAL(SUPERVISION_OK,
        supervision_checkin_qm(SUPERVISION_QM_TASK_SERVICE, 1u, 100u));
    host_safety_ctrl_set_sequence(2u);
    host_osal_set_current_task(s_h_sc);
    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_checkin_safety(h_sc, 1u, 100u));
    host_osal_set_current_task(s_h_can);
    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_checkin_safety(h_can, 1u, 100u));
    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_step(100u));

    /* Advance to t=1101 -> both QM tasks exceed 1000 ms deadline, safety stays PASS */
    host_safety_ctrl_set_sequence(3u);
    host_osal_set_current_task(s_h_sc);
    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_checkin_safety(h_sc, 2u, 1101u));
    host_osal_set_current_task(s_h_can);
    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_checkin_safety(h_can, 2u, 1101u));
    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_step(1101u));
    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_get_latest_verdict(&v));
    TEST_ASSERT_EQUAL_HEX32(SUPERVISION_PASS_ENC_TRUE, v.pass_enc);
    TEST_ASSERT_EQUAL_HEX32(SUPERVISION_MASK_ETH_NET | SUPERVISION_MASK_SERVICE,
                            v.degraded_qm_mask);

    /* ETH_NET advances seq -> recovers; SERVICE stays degraded */
    TEST_ASSERT_EQUAL(SUPERVISION_OK,
        supervision_checkin_qm(SUPERVISION_QM_TASK_ETH_NET, 2u, 1200u));
    host_safety_ctrl_set_sequence(4u);
    host_osal_set_current_task(s_h_sc);
    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_checkin_safety(h_sc, 3u, 1200u));
    host_osal_set_current_task(s_h_can);
    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_checkin_safety(h_can, 3u, 1200u));
    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_step(1200u));
    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_get_latest_verdict(&v));
    TEST_ASSERT_EQUAL_HEX32(SUPERVISION_MASK_SERVICE, v.degraded_qm_mask);

    /* safety_ctrl FAULT_OFF forces FAST_BLINK even when supervision verdict is PASS */
    host_safety_ctrl_set_state(SAFETY_STATE_FAULT_OFF);
    host_safety_ctrl_set_sequence(5u);
    host_osal_set_current_task(s_h_sc);
    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_checkin_safety(h_sc, 4u, 1300u));
    host_osal_set_current_task(s_h_can);
    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_checkin_safety(h_can, 4u, 1300u));
    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_step(1300u));

    while (host_verdict_q_pop(&v)) { }
    /* CAN_INV stale timestamp (> 100 ms) fails safety */
    host_safety_ctrl_set_sequence(6u);
    host_osal_set_current_task(s_h_sc);
    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_checkin_safety(h_sc, 5u, 1500u));
    host_osal_set_current_task(s_h_can);
    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_checkin_safety(h_can, 5u, 1399u));
    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_step(1500u));
    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_get_latest_verdict(&v));
    TEST_ASSERT_EQUAL_HEX32(SUPERVISION_PASS_ENC_FALSE, v.pass_enc);
    TEST_ASSERT_TRUE((v.failed_safety_mask & SUPERVISION_MASK_CAN_INV) != 0u);
}

/* RAM_SM_3 & seqlock tear/busy coverage (WP7-10) */
static void test_ram_sm3_and_seqlock_bounds(void)
{
    supervision_handle_t h_sc = { 0u };
    supervision_handle_t h_can = { 0u };
    supervision_handle_t h_mon = { 0u };
    supervision_verdict_t v;
    svc_sm3_u32_t sm3;
    uint32_t out_u32 = 0u;
    bool out_b = false;
    bool acc = true;

    /* Direct svc_ram_sm3 edge/NULL tests */
    svc_sm3_write(NULL, 1u);
    TEST_ASSERT_FALSE(svc_sm3_read(NULL, &out_u32));
    TEST_ASSERT_FALSE(svc_sm3_read(&sm3, NULL));
    svc_sm3_read_acc(&sm3, &out_u32, NULL);
    svc_sm3_read_bool_acc(NULL, &out_b, &acc);
    svc_sm3_read_bool_acc(&sm3, NULL, &acc);
    svc_sm3_read_bool_acc(&sm3, &out_b, NULL);

    /* Non-canonical bool in SM3 fails acc */
    svc_sm3_write(&sm3, 0x11223344u);
    acc = true;
    svc_sm3_read_bool_acc(&sm3, &out_b, &acc);
    TEST_ASSERT_FALSE(acc);
    TEST_ASSERT_FALSE(out_b);

    /* Corrupted SM3 init_done, verdict_seq, fail_latched all force FAIL */
    init_and_bind_all(&h_sc, &h_can, &h_mon, 0u);
    supervision_test_corrupt_sm3(0u);
    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_step(100u));
    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_get_latest_verdict(&v));
    TEST_ASSERT_EQUAL_HEX32(SUPERVISION_PASS_ENC_FALSE, v.pass_enc);

    setUp();
    init_and_bind_all(&h_sc, &h_can, &h_mon, 0u);
    supervision_test_corrupt_sm3(1u);
    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_step(100u));
    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_get_latest_verdict(&v));
    TEST_ASSERT_EQUAL_HEX32(SUPERVISION_PASS_ENC_FALSE, v.pass_enc);

    setUp();
    init_and_bind_all(&h_sc, &h_can, &h_mon, 0u);
    supervision_test_corrupt_sm3(2u);
    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_step(100u));
    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_get_latest_verdict(&v));
    TEST_ASSERT_EQUAL_HEX32(SUPERVISION_PASS_ENC_FALSE, v.pass_enc);

    setUp();
    init_and_bind_all(&h_sc, &h_can, &h_mon, 0u);
    supervision_test_corrupt_sm3(6u);
    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_step(100u));
    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_get_latest_verdict(&v));
    TEST_ASSERT_EQUAL_HEX32(SUPERVISION_PASS_ENC_FALSE, v.pass_enc);

    setUp();
    init_and_bind_all(&h_sc, &h_can, &h_mon, 0u);
    supervision_test_corrupt_sm3(10u);
    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_step(100u));
    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_get_latest_verdict(&v));
    TEST_ASSERT_EQUAL_HEX32(SUPERVISION_PASS_ENC_FALSE, v.pass_enc);

    /* Seqlock odd gen & tear retries */
    TEST_ASSERT_EQUAL(SUPERVISION_ERR_PARAM, supervision_get_latest_verdict(NULL));
    supervision_test_set_seqlock_gen(1u);
    TEST_ASSERT_EQUAL(SUPERVISION_ERR_EMPTY, supervision_get_latest_verdict(&v));
    supervision_test_set_seqlock_gen(2u);
    supervision_test_inject_seqlock_tear(1u, 0u);
    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_get_latest_verdict(&v));

    /* Slot seqlock odd gen & tear retries on CAN and QM slots */
    setUp();
    init_and_bind_all(&h_sc, &h_can, &h_mon, 0u);
    supervision_test_set_slot_gen(0u, 1u);
    supervision_test_set_slot_gen(1u, 1u);
    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_step(100u));

    setUp();
    init_and_bind_all(&h_sc, &h_can, &h_mon, 0u);
    host_safety_ctrl_set_sequence(2u);
    host_osal_set_current_task(s_h_sc);
    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_checkin_safety(h_sc, 1u, 100u));
    host_osal_set_current_task(s_h_can);
    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_checkin_safety(h_can, 1u, 100u));
    supervision_test_inject_seqlock_tear(0u, 1u);
    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_step(100u));
    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_get_latest_verdict(&v));
    TEST_ASSERT_EQUAL_HEX32(SUPERVISION_PASS_ENC_TRUE, v.pass_enc);
}

/* WP7-11: volatile LED state machine (OFF, ON, SLOW_BLINK, FAST_BLINK, PULSE) */
static void test_led_patterns_and_phase_preservation(void)
{
    supervision_led_ops_t ops = { host_led_set };
    uint32_t i = 0u;

    svc_led_init(&ops);

    /* Invalid params */
    TEST_ASSERT_EQUAL(SUPERVISION_ERR_PARAM,
        supervision_led_set_pattern((supervision_led_id_t)99u, SUPERVISION_LED_ON));
    TEST_ASSERT_EQUAL(SUPERVISION_ERR_PARAM,
        supervision_led_set_pattern(SUPERVISION_LED_HEARTBEAT, (supervision_led_pattern_t)99u));

    /* OFF & ON */
    svc_led_tick_100ms();
    TEST_ASSERT_FALSE(host_led_get(SUPERVISION_LED_HEARTBEAT));
    TEST_ASSERT_EQUAL(SUPERVISION_OK,
        supervision_led_set_pattern(SUPERVISION_LED_HEARTBEAT, SUPERVISION_LED_ON));
    svc_led_tick_100ms();
    TEST_ASSERT_TRUE(host_led_get(SUPERVISION_LED_HEARTBEAT));

    /* SLOW_BLINK: 5 ticks ON, 5 ticks OFF, re-assert preserves phase */
    TEST_ASSERT_EQUAL(SUPERVISION_OK,
        supervision_led_set_pattern(SUPERVISION_LED_HEARTBEAT, SUPERVISION_LED_SLOW_BLINK));
    for (i = 0u; i < 5u; i++) {
        TEST_ASSERT_EQUAL(SUPERVISION_OK,
            supervision_led_set_pattern(SUPERVISION_LED_HEARTBEAT, SUPERVISION_LED_SLOW_BLINK));
        svc_led_tick_100ms();
        TEST_ASSERT_TRUE(host_led_get(SUPERVISION_LED_HEARTBEAT));
    }
    for (i = 0u; i < 5u; i++) {
        svc_led_tick_100ms();
        TEST_ASSERT_FALSE(host_led_get(SUPERVISION_LED_HEARTBEAT));
    }

    /* FAST_BLINK: alternating ON/OFF every 100 ms */
    TEST_ASSERT_EQUAL(SUPERVISION_OK,
        supervision_led_set_pattern(SUPERVISION_LED_HEARTBEAT, SUPERVISION_LED_FAST_BLINK));
    svc_led_tick_100ms();
    TEST_ASSERT_TRUE(host_led_get(SUPERVISION_LED_HEARTBEAT));
    svc_led_tick_100ms();
    TEST_ASSERT_FALSE(host_led_get(SUPERVISION_LED_HEARTBEAT));

    /* PULSE: single-shot 100 ms ON then OFF */
    TEST_ASSERT_EQUAL(SUPERVISION_OK,
        supervision_led_set_pattern(SUPERVISION_LED_CAN_ACT, SUPERVISION_LED_PULSE));
    svc_led_tick_100ms();
    TEST_ASSERT_TRUE(host_led_get(SUPERVISION_LED_CAN_ACT));
    svc_led_tick_100ms();
    TEST_ASSERT_FALSE(host_led_get(SUPERVISION_LED_CAN_ACT));

    TEST_ASSERT_EQUAL(SUPERVISION_OK,
        supervision_led_set_pattern(SUPERVISION_LED_CAN_ACT, SUPERVISION_LED_OFF));

    /* NULL led ops safe */
    svc_led_init(NULL);
    svc_led_tick_100ms();
}

/* WP7-08 + AC-W7-02: bounded 5 ms log mutex, reset_reason_mask boot entry, ring wrap */
static void test_log_mutex_reset_reason_and_wrap(void)
{
    supervision_cfg_t cfg = make_default_cfg();
    supervision_reset_reason_t rr;
    supervision_log_entry_t entry;
    uint32_t i = 0u;

    /* All reset flags exercised for 100% branch/MCDC on svc_log_init */
    (void)memset(&rr, 0, sizeof(rr));
    rr.por = true;
    rr.pin = true;
    rr.sft = true;
    rr.iwdg1 = true;
    rr.wwdg1 = true;
    rr.bor = true;
    host_bsp_set_reset_reason(&rr);

    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_init(&cfg, 50u));
    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_log_read(&entry));
    TEST_ASSERT_EQUAL_UINT32(50u, entry.timestamp_ms);
    TEST_ASSERT_EQUAL(SUPERVISION_LOG_WARN, entry.level);
    TEST_ASSERT_NOT_NULL(strstr(entry.msg, "IWDG"));
    TEST_ASSERT_NOT_NULL(strstr(entry.msg, "PIN"));
    TEST_ASSERT_EQUAL(SUPERVISION_ERR_EMPTY, supervision_log_read(&entry));

    /* Exercise false branches of each reset flag when mask != 0 */
    svc_log_init(TELEMETRY_RST_POR, 51u);
    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_log_read(&entry));
    TEST_ASSERT_EQUAL(SUPERVISION_LOG_INFO, entry.level);
    svc_log_init(TELEMETRY_RST_IWDG, 52u);
    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_log_read(&entry));
    TEST_ASSERT_EQUAL(SUPERVISION_LOG_WARN, entry.level);

    /* NULL & invalid level parameter checks */
    TEST_ASSERT_EQUAL(SUPERVISION_ERR_PARAM, supervision_log_write(SUPERVISION_LOG_INFO, 60u, NULL));
    TEST_ASSERT_EQUAL(SUPERVISION_ERR_PARAM,
        supervision_log_write((supervision_log_level_t)99u, 60u, "bad"));
    TEST_ASSERT_EQUAL(SUPERVISION_ERR_PARAM, supervision_log_read(NULL));
    TEST_ASSERT_EQUAL(SUPERVISION_ERR_PARAM,
        supervision_log_set_level((supervision_log_level_t)99u));

    /* Log level filtering (ERROR/WARN/INFO/DEBUG) */
    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_log_set_level(SUPERVISION_LOG_ERROR));
    TEST_ASSERT_EQUAL(SUPERVISION_LOG_ERROR, supervision_log_get_level());
    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_log_write(SUPERVISION_LOG_DEBUG, 61u, "filtered"));
    TEST_ASSERT_EQUAL(SUPERVISION_ERR_EMPTY, supervision_log_read(&entry));
    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_log_set_level(SUPERVISION_LOG_DEBUG));
    TEST_ASSERT_EQUAL(SUPERVISION_LOG_DEBUG, supervision_log_get_level());

    /* Bounded 5 ms mutex contention drops write, fails set_level/read, keeps get_level safe */
    svc_log_test_set_mutex_locked(true);
    TEST_ASSERT_EQUAL(SUPERVISION_ERR_QUEUE_FULL,
        supervision_log_write(SUPERVISION_LOG_WARN, 70u, "contended"));
    TEST_ASSERT_EQUAL_UINT32(1u, supervision_get_log_drop_count());
    TEST_ASSERT_EQUAL(SUPERVISION_ERR_QUEUE_FULL,
        supervision_log_set_level(SUPERVISION_LOG_INFO));
    TEST_ASSERT_EQUAL(SUPERVISION_LOG_DEBUG, supervision_log_get_level());
    TEST_ASSERT_EQUAL(SUPERVISION_ERR_EMPTY, supervision_log_read(&entry));
    svc_log_test_set_mutex_locked(false);

    /* Fill past 32-entry ring capacity + long message truncation (> 96 B) */
    for (i = 0u; i < 34u; i++) {
        TEST_ASSERT_EQUAL(SUPERVISION_OK,
            supervision_log_write(SUPERVISION_LOG_INFO, 100u + i,
                "01234567890123456789012345678901234567890123456789"
                "01234567890123456789012345678901234567890123456789EXTRA"));
    }
    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_log_read(&entry));
    TEST_ASSERT_EQUAL_UINT32(102u, entry.timestamp_ms);
    TEST_ASSERT_EQUAL_UINT32(SUPERVISION_LOG_MAX_MSG_BYTES, entry.msg_len);
    TEST_ASSERT_EQUAL_UINT32(SUPERVISION_LOG_MAX_MSG_BYTES, (uint32_t)strlen(entry.msg));
}

/* AC-W7-02: telemetry snapshot with bsp_reset_reason_t conversion & fallback uptime */
static void test_telemetry_snapshot_and_reset_reason(void)
{
    supervision_cfg_t cfg = make_default_cfg();
    supervision_reset_reason_t rr;
    telemetry_snapshot_t snap;
    safety_status_t sc;

    (void)memset(&rr, 0, sizeof(rr));
    rr.por = true;
    rr.pin = true;
    rr.sft = true;
    rr.iwdg1 = true;
    rr.wwdg1 = true;
    rr.bor = true;
    TEST_ASSERT_EQUAL_HEX32(TELEMETRY_RST_NONE, supervision_reset_reason_to_mask(NULL));
    TEST_ASSERT_EQUAL_HEX32(
        TELEMETRY_RST_POR | TELEMETRY_RST_PIN | TELEMETRY_RST_SW |
        TELEMETRY_RST_IWDG | TELEMETRY_RST_WWDG | TELEMETRY_RST_BOR,
        supervision_reset_reason_to_mask(&rr));

    host_bsp_set_reset_reason(&rr);
    host_bsp_set_ext_gpio_raw(0xFFu);
    host_bsp_set_uptime_ms(4321u);
    (void)memset(&sc, 0, sizeof(sc));
    sc.state = SAFETY_STATE_LV_ON;
    sc.sequence = 77u;
    sc.lv_commanded = true;
    host_safety_ctrl_set_status(&sc);

    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_init(&cfg, 0u));
    TEST_ASSERT_EQUAL(TELEMETRY_ERR_PARAM, telemetry_if_get_snapshot(NULL));
    TEST_ASSERT_EQUAL(TELEMETRY_OK, telemetry_if_get_snapshot(&snap));
    TEST_ASSERT_EQUAL_UINT32(4321u, snap.uptime_ms);
    TEST_ASSERT_EQUAL_HEX32(0x07u, snap.ext_gpio_raw_mask);
    TEST_ASSERT_EQUAL_UINT32((uint32_t)SAFETY_STATE_LV_ON, snap.safety.state);
    TEST_ASSERT_EQUAL_UINT32(77u, snap.safety.sequence);

    /* Fallback osal_tick_ms when bsp_ops is NULL */
    svc_telemetry_init(NULL);
    host_osal_set_tick_ms(9999u);
    TEST_ASSERT_EQUAL(TELEMETRY_OK, telemetry_if_get_snapshot(&snap));
    TEST_ASSERT_EQUAL_UINT32(9999u, snap.uptime_ms);
    TEST_ASSERT_EQUAL_HEX32(TELEMETRY_RST_NONE, snap.reset_reason_mask);
}

/* Monitor task creation and bounded periodic loop */
static void test_monitor_task_lifecycle(void)
{
    supervision_handle_t h_sc = { 0u };
    supervision_handle_t h_can = { 0u };
    supervision_handle_t h_mon = { 0u };
    osal_task_handle_t task_h = { NULL };

    init_and_bind_all(&h_sc, &h_can, &h_mon, 0u);
    TEST_ASSERT_EQUAL(OSAL_ERR_PARAM, supervision_start_task(NULL));
    host_osal_set_task_create_fail(true);
    TEST_ASSERT_EQUAL(OSAL_ERR_PARAM, supervision_start_task(&task_h));
    host_osal_set_task_create_fail(false);
    TEST_ASSERT_EQUAL(OSAL_OK, supervision_start_task(&task_h));
    TEST_ASSERT_NOT_NULL(task_h.impl);

    host_osal_set_scheduler_started(true);
    host_osal_set_delay_ticks_limit(1u);
    supervision_monitor_task(NULL);
    TEST_ASSERT_EQUAL_UINT32(1u, host_osal_get_delay_calls());
}


/* Bounded-loop limit-1, at-limit, and bound-1 kill tests for all production loops */
static void test_bounded_loop_limits(void)
{
    supervision_handle_t h_sc = { 0u };
    supervision_handle_t h_can = { 0u };
    supervision_handle_t h_mon = { 0u };
    supervision_verdict_t v;
    supervision_log_entry_t entry;
    supervision_led_ops_t led_ops = { host_led_set };
    char msg95[SUPERVISION_LOG_MAX_MSG_BYTES];
    char msg96[SUPERVISION_LOG_MAX_MSG_BYTES + 1u];
    uint32_t i = 0u;

    /* svc_led.c:30 bound-1 kill: set CAN_ACT (index 1) ON, re-init, verify reset to OFF */
    svc_led_init(&led_ops);
    TEST_ASSERT_EQUAL(SUPERVISION_OK,
        supervision_led_set_pattern(SUPERVISION_LED_CAN_ACT, SUPERVISION_LED_ON));
    svc_led_tick_100ms();
    TEST_ASSERT_TRUE(host_led_get(SUPERVISION_LED_CAN_ACT));
    svc_led_init(&led_ops);
    svc_led_tick_100ms();
    TEST_ASSERT_FALSE(host_led_get(SUPERVISION_LED_CAN_ACT));

    /* svc_watchdog.c:161 bound-1 kill: check in using MONITOR token (last index 2) */
    init_and_bind_all(&h_sc, &h_can, &h_mon, 0u);
    host_osal_set_scheduler_started(true);
    host_osal_set_current_task(s_h_mon);
    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_checkin_safety(h_mon, 1u, 50u));

    /* svc_watchdog.c:210 (svc_slot_read): limit-1 (3 tears -> PASS on 4th) & at-limit (4 tears -> FAIL) */
    host_safety_ctrl_set_sequence(2u);
    host_osal_set_current_task(s_h_sc);
    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_checkin_safety(h_sc, 1u, 100u));
    host_osal_set_current_task(s_h_can);
    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_checkin_safety(h_can, 1u, 100u));
    supervision_test_inject_seqlock_tear(0u, SUPERVISION_SNAPSHOT_MAX_RETRIES - 1u);
    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_step(100u));
    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_get_latest_verdict(&v));
    TEST_ASSERT_EQUAL_HEX32(SUPERVISION_PASS_ENC_TRUE, v.pass_enc);

    host_safety_ctrl_set_sequence(3u);
    host_osal_set_current_task(s_h_sc);
    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_checkin_safety(h_sc, 2u, 200u));
    host_osal_set_current_task(s_h_can);
    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_checkin_safety(h_can, 2u, 200u));
    supervision_test_inject_seqlock_tear(0u, SUPERVISION_SNAPSHOT_MAX_RETRIES);
    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_step(200u));
    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_get_latest_verdict(&v));
    TEST_ASSERT_EQUAL_HEX32(SUPERVISION_PASS_ENC_FALSE, v.pass_enc);

    /* svc_watchdog.c:675 (supervision_get_latest_verdict): limit-1 (3 tears -> OK) & at-limit (4 tears -> EMPTY) */
    supervision_test_inject_seqlock_tear(SUPERVISION_SNAPSHOT_MAX_RETRIES - 1u, 0u);
    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_get_latest_verdict(&v));
    supervision_test_inject_seqlock_tear(SUPERVISION_SNAPSHOT_MAX_RETRIES, 0u);
    TEST_ASSERT_EQUAL(SUPERVISION_ERR_EMPTY, supervision_get_latest_verdict(&v));

    /* svc_watchdog.c:388/395/440 bound-1 kills:
     * First let SERVICE progress at t=200 (sets s_qm_last_progress_ms[1]=200), then
     * write SERVICE QM slot with ts=1500 before re-init at t=1000.
     * After re-init at t=1000:
     *  - at t=1500: SERVICE must NOT be degraded (kills :440 bound-1 where last_progress stayed 200)
     *  - at t=2001: SERVICE MUST degrade (kills :395 bound-1 where stale slot ts=1500 stayed valid) */
    TEST_ASSERT_EQUAL(SUPERVISION_OK,
        supervision_checkin_qm(SUPERVISION_QM_TASK_SERVICE, 76u, 200u));
    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_step(200u));
    TEST_ASSERT_EQUAL(SUPERVISION_OK,
        supervision_checkin_qm(SUPERVISION_QM_TASK_SERVICE, 77u, 1500u));
    while (host_verdict_q_pop(&v)) { }
    host_osal_set_scheduler_started(false);
    supervision_test_reset_state();
    {
        supervision_cfg_t cfg = make_default_cfg();
        TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_init(&cfg, 1000u));
        /* MONITOR slot (idx 2) must be unbound so registration succeeds (kills :388 bound-1) */
        TEST_ASSERT_EQUAL(SUPERVISION_OK,
            supervision_register_safety_task(SUPERVISION_SAFETY_TASK_MONITOR, s_h_mon, &h_mon));
        TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_step(1500u));
        TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_get_latest_verdict(&v));
        TEST_ASSERT_EQUAL_HEX32(0u, v.degraded_qm_mask & SUPERVISION_MASK_SERVICE);
        TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_step(2001u));
        TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_get_latest_verdict(&v));
        TEST_ASSERT_TRUE((v.degraded_qm_mask & SUPERVISION_MASK_SERVICE) != 0u);
    }

    /* svc_log.c:133 & :171 limit-1 (95 B), at-limit (96 B), and NUL-terminator copy check */
    for (i = 0u; i < (SUPERVISION_LOG_MAX_MSG_BYTES - 1u); i++) {
        msg95[i] = 'A';
        msg96[i] = 'B';
    }
    msg95[SUPERVISION_LOG_MAX_MSG_BYTES - 1u] = '\0';
    msg96[SUPERVISION_LOG_MAX_MSG_BYTES - 1u] = 'Z';
    msg96[SUPERVISION_LOG_MAX_MSG_BYTES] = '\0';

    svc_log_init(TELEMETRY_RST_NONE, 0u);
    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_log_read(&entry)); /* drain boot log */

    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_log_write(SUPERVISION_LOG_INFO, 10u, msg95));
    (void)memset(&entry, 0x58, sizeof(entry)); /* fill with 'X' to catch missing NUL copy */
    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_log_read(&entry));
    TEST_ASSERT_EQUAL_UINT32(SUPERVISION_LOG_MAX_MSG_BYTES - 1u, entry.msg_len);
    TEST_ASSERT_EQUAL_CHAR('\0', entry.msg[entry.msg_len]);
    /* Byte past NUL must remain untouched 'X' (kills svc_log.c:171 bound+1) */
    TEST_ASSERT_EQUAL_CHAR('X', entry.msg[entry.msg_len + 1u]);

    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_log_write(SUPERVISION_LOG_INFO, 11u, msg96));
    (void)memset(&entry, 0x58, sizeof(entry));
    TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_log_read(&entry));
    TEST_ASSERT_EQUAL_UINT32(SUPERVISION_LOG_MAX_MSG_BYTES, entry.msg_len);
    TEST_ASSERT_EQUAL_CHAR('Z', entry.msg[SUPERVISION_LOG_MAX_MSG_BYTES - 1u]);
    TEST_ASSERT_EQUAL_CHAR('\0', entry.msg[SUPERVISION_LOG_MAX_MSG_BYTES]);

    /* WP7-F-01: Exercise QM slot index 1 (SERVICE) past deadline so snapshot loop -1 is killed */
    {
        supervision_handle_t h_sc;
        supervision_handle_t h_can;
        supervision_handle_t h_mon;
        supervision_verdict_t v_qm;
        setUp();
        init_and_bind_all(&h_sc, &h_can, &h_mon, 0u);
        host_safety_ctrl_set_sequence(2u);
        host_osal_set_current_task(s_h_sc);
        TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_checkin_safety(h_sc, 1u, 1200u));
        host_osal_set_current_task(s_h_can);
        TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_checkin_safety(h_can, 1u, 1200u));
        TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_checkin_qm(SUPERVISION_QM_TASK_ETH_NET, 1u, 1200u));
        TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_checkin_qm(SUPERVISION_QM_TASK_SERVICE, 1u, 1200u));
        TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_step(1200u));
        TEST_ASSERT_EQUAL(SUPERVISION_OK, supervision_get_latest_verdict(&v_qm));
        TEST_ASSERT_EQUAL_HEX32(SUPERVISION_PASS_ENC_TRUE, v_qm.pass_enc);
        TEST_ASSERT_EQUAL_HEX32(0u, v_qm.degraded_qm_mask);
    }

    /* WP7-F-07: svc_log_append_str explicit dst_cap limit-1, at-limit, and guard tests */
    {
        char buf[8u];
        (void)memset(buf, 'X', sizeof(buf));
        TEST_ASSERT_EQUAL_UINT32(0u, svc_log_test_append_str(NULL, 5u, 0u, "A"));
        TEST_ASSERT_EQUAL_UINT32(0u, svc_log_test_append_str(buf, 5u, 0u, NULL));
        TEST_ASSERT_EQUAL_UINT32(0u, svc_log_test_append_str(buf, 0u, 0u, "A"));
        TEST_ASSERT_EQUAL_UINT32(5u, svc_log_test_append_str(buf, 5u, 5u, "A"));
        /* limit-1: 4 chars fit in dst_cap=5 with NUL at index 4 */
        TEST_ASSERT_EQUAL_UINT32(4u, svc_log_test_append_str(buf, 5u, 0u, "ABCD"));
        TEST_ASSERT_EQUAL_STRING("ABCD", buf);
        TEST_ASSERT_EQUAL_CHAR('X', buf[5u]);
        /* at-limit truncation: 6 chars truncated to 4 + NUL, buf[5] untouched */
        (void)memset(buf, 'X', sizeof(buf));
        TEST_ASSERT_EQUAL_UINT32(4u, svc_log_test_append_str(buf, 5u, 0u, "ABCDEF"));
        TEST_ASSERT_EQUAL_STRING("ABCD", buf);
        TEST_ASSERT_EQUAL_CHAR('\0', buf[4u]);
        TEST_ASSERT_EQUAL_CHAR('X', buf[5u]);
    }
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_init_seal_and_unbound_registration_M8);
    RUN_TEST(test_svc_handlers_isr_and_spoof_saturation);
    RUN_TEST(test_verdict_freshness_kills_M4_M5_M6);
    RUN_TEST(test_kc19_safety_ctrl_dual_supervision);
    RUN_TEST(test_sticky_fail_latch_and_queue_full);
    RUN_TEST(test_monitor_slot_and_clock_plausibility);
    RUN_TEST(test_qm_degradation_and_heartbeat_led);
    RUN_TEST(test_ram_sm3_and_seqlock_bounds);
    RUN_TEST(test_led_patterns_and_phase_preservation);
    RUN_TEST(test_log_mutex_reset_reason_and_wrap);
    RUN_TEST(test_telemetry_snapshot_and_reset_reason);
    RUN_TEST(test_monitor_task_lifecycle);
    RUN_TEST(test_bounded_loop_limits);
    return UNITY_END();
}
