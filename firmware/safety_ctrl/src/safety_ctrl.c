#if defined(SAFETY_CTRL_TEST_HOOKS) && defined(BUILD_PROFILE_RELEASE)
#error "SAFETY_CTRL_TEST_HOOKS hooks must not be compiled in a RELEASE build"
#endif
#include "safety_ctrl.h"
#include "safety_ctrl_internal.h"
#include "lv_output_if.h"
#include "vbat_if.h"
#include "vbat_telemetry_if.h"
#include "inverter_if.h"
#include "revd_if.h"
#include "iwdg_if.h"
#include "time_if.h"
#include "selftest_if.h"
#include "lv_state_machine.h"
#include "watchdog_gate.h"
#include "program_flow.h"
#include "safety_ram_sm3.h"
#include <stddef.h>

#ifdef SAFETY_CTRL_USE_FREERTOS
#include "FreeRTOS.h"
#include "queue.h"
#endif

/* DEV-005: Compiler/memory barrier for seqlock-protected RO snapshot publication (ED-05, ED-25) */
#ifdef SAFETY_CTRL_TARGET_STM32H7
#define SAFETY_DMB() __asm__ volatile("dmb sy" ::: "memory")
#else
#define SAFETY_DMB() __asm__ volatile("" ::: "memory")
#endif

typedef struct {
    safety_request_t req;
    safety_source_t  src;
} safety_queue_item_t;

/* AC-W1-01: Queue carries canonical supervision_verdict_t directly */
typedef supervision_verdict_t safety_mon_item_t;

/* WP2-L4-01 (DEV-005): Place WP2 static state in WP1 MPU DTCM regions on target
 * (.safety_ctrl_data at 0x20005000, 2 KB RW for safety_ctrl only;
 *  .safety_snapshot  at 0x20006400, 512 B RW for safety_ctrl, RO for readers). */
#ifdef SAFETY_CTRL_TARGET_STM32H7
#define KDI1_SAFETY_CTRL_DATA __attribute__((section(".safety_ctrl_data")))
#define KDI1_SAFETY_SNAPSHOT  __attribute__((section(".safety_snapshot")))
#else
#define KDI1_SAFETY_CTRL_DATA
#define KDI1_SAFETY_SNAPSHOT
#endif

static lv_sm_t          s_sm                     KDI1_SAFETY_CTRL_DATA;
static watchdog_gate_t  s_wg                     KDI1_SAFETY_CTRL_DATA;
static program_flow_t   s_pf                     KDI1_SAFETY_CTRL_DATA;
static safety_sm3_u32_t s_seq_sm3                KDI1_SAFETY_CTRL_DATA;
static safety_sm3_u32_t s_init_valid_sm3         KDI1_SAFETY_CTRL_DATA;
static safety_sm3_u32_t s_last_gpio_chk_ms_sm3   KDI1_SAFETY_CTRL_DATA;
static safety_sm3_u32_t s_rt_st_pending_sm3      KDI1_SAFETY_CTRL_DATA;
static safety_sm3_u32_t s_rt_st_start_ms_sm3     KDI1_SAFETY_CTRL_DATA;
static bool                 s_queues_ready           KDI1_SAFETY_CTRL_DATA;
static bool                 s_sup_bound              KDI1_SAFETY_CTRL_DATA;
static supervision_handle_t s_sup_handle             KDI1_SAFETY_CTRL_DATA;
static uint32_t             s_sup_checkin_fail_count KDI1_SAFETY_CTRL_DATA;

/* ED-05 / ED-25: Seqlock-protected double-buffered read-only snapshot. */
static safety_status_t   s_snap_buf[2] KDI1_SAFETY_SNAPSHOT;
static volatile uint32_t s_snap_idx    KDI1_SAFETY_SNAPSHOT;
static volatile uint32_t s_snap_seq    KDI1_SAFETY_SNAPSHOT;

#ifdef SAFETY_CTRL_TEST_HOOKS
static bool s_test_snap_tear;
/* Bounded-loop tests: tear only the first s_test_snap_tear_left consistent-read
 * attempts, and count the attempts of the last safety_read_snapshot() call. */
static uint32_t s_test_snap_tear_left;
static uint32_t s_test_snap_attempts;
#endif

#ifdef SAFETY_CTRL_USE_FREERTOS
static QueueHandle_t s_req_q KDI1_SAFETY_CTRL_DATA;
static QueueHandle_t s_mon_q KDI1_SAFETY_CTRL_DATA;
#else
static safety_queue_item_t s_req_ring[SAFETY_CTRL_QUEUE_DEPTH] KDI1_SAFETY_CTRL_DATA;
static uint32_t            s_req_head                          KDI1_SAFETY_CTRL_DATA;
static uint32_t            s_req_tail                          KDI1_SAFETY_CTRL_DATA;
static uint32_t            s_req_count                         KDI1_SAFETY_CTRL_DATA;

static safety_mon_item_t   s_mon_ring[SAFETY_CTRL_MON_QUEUE_DEPTH] KDI1_SAFETY_CTRL_DATA;
static uint32_t            s_mon_head                              KDI1_SAFETY_CTRL_DATA;
static uint32_t            s_mon_tail                              KDI1_SAFETY_CTRL_DATA;
static uint32_t            s_mon_count                             KDI1_SAFETY_CTRL_DATA;
#endif

static void safety_queues_reset(void)
{
#ifdef SAFETY_CTRL_USE_FREERTOS
    static StaticQueue_t s_req_q_ctrl KDI1_SAFETY_CTRL_DATA;
    static uint8_t       s_req_q_buf[SAFETY_CTRL_QUEUE_DEPTH * sizeof(safety_queue_item_t)] KDI1_SAFETY_CTRL_DATA;
    static StaticQueue_t s_mon_q_ctrl KDI1_SAFETY_CTRL_DATA;
    static uint8_t       s_mon_q_buf[SAFETY_CTRL_MON_QUEUE_DEPTH * sizeof(safety_mon_item_t)] KDI1_SAFETY_CTRL_DATA;
    s_req_q = xQueueCreateStatic((UBaseType_t)SAFETY_CTRL_QUEUE_DEPTH,
                                 (UBaseType_t)sizeof(safety_queue_item_t),
                                 s_req_q_buf, &s_req_q_ctrl);
    s_mon_q = xQueueCreateStatic((UBaseType_t)SAFETY_CTRL_MON_QUEUE_DEPTH,
                                 (UBaseType_t)sizeof(safety_mon_item_t),
                                 s_mon_q_buf, &s_mon_q_ctrl);
#else
    s_req_head = 0u;
    s_req_tail = 0u;
    s_req_count = 0u;
    s_mon_head = 0u;
    s_mon_tail = 0u;
    s_mon_count = 0u;
#endif
}

static bool safety_req_push(safety_request_t req, safety_source_t src)
{
    bool ok = false;
    const safety_queue_item_t item = { req, src };

    if (s_queues_ready) {
#ifdef SAFETY_CTRL_USE_FREERTOS
        if (s_req_q != NULL) {
            ok = (xQueueSend(s_req_q, &item, (TickType_t)0) == pdPASS);
        }
#else
        if (s_req_count < SAFETY_CTRL_QUEUE_DEPTH) {
            s_req_ring[s_req_tail] = item;
            s_req_tail = (s_req_tail + 1u) % SAFETY_CTRL_QUEUE_DEPTH;
            s_req_count++;
            ok = true;
        }
#endif
    }
    return ok;
}

static bool safety_req_pop(safety_queue_item_t *out_item)
{
    bool got = false;
#ifdef SAFETY_CTRL_USE_FREERTOS
    if (s_req_q != NULL) {
        got = (xQueueReceive(s_req_q, out_item, (TickType_t)0) == pdPASS);
    }
#else
    if (s_req_count > 0u) {
        *out_item = s_req_ring[s_req_head];
        s_req_head = (s_req_head + 1u) % SAFETY_CTRL_QUEUE_DEPTH;
        s_req_count--;
        got = true;
    }
#endif
    return got;
}

static bool safety_mon_push(const supervision_verdict_t *verdict)
{
    bool ok = false;

    /* ED-27 / AC-W1-01: Depth-4 queue, timeout 0; on queue-full, 150 ms staleness rule fails it */
    if (s_queues_ready && (verdict != NULL)) {
#ifdef SAFETY_CTRL_USE_FREERTOS
        if (s_mon_q != NULL) {
            ok = (xQueueSend(s_mon_q, verdict, (TickType_t)0) == pdPASS);
        }
#else
        if (s_mon_count < SAFETY_CTRL_MON_QUEUE_DEPTH) {
            s_mon_ring[s_mon_tail] = *verdict;
            s_mon_tail = (s_mon_tail + 1u) % SAFETY_CTRL_MON_QUEUE_DEPTH;
            s_mon_count++;
            ok = true;
        }
#endif
    }
    return ok;
}

static bool safety_mon_pop(safety_mon_item_t *out_item)
{
    bool got = false;
#ifdef SAFETY_CTRL_USE_FREERTOS
    if (s_mon_q != NULL) {
        got = (xQueueReceive(s_mon_q, out_item, (TickType_t)0) == pdPASS);
    }
#else
    if (s_mon_count > 0u) {
        *out_item = s_mon_ring[s_mon_head];
        s_mon_head = (s_mon_head + 1u) % SAFETY_CTRL_MON_QUEUE_DEPTH;
        s_mon_count--;
        got = true;
    }
#endif
    return got;
}

static void safety_publish_snapshot(const safety_status_t *snap)
{
    const uint32_t next_idx = (s_snap_idx == 0u) ? 1u : 0u;
    const uint32_t seq_odd = s_snap_seq + 1u;

    s_snap_seq = seq_odd;
    SAFETY_DMB();
    s_snap_buf[next_idx] = *snap;
    s_snap_idx = next_idx;
    SAFETY_DMB();
    s_snap_seq = seq_odd + 1u;
}

static safety_status_t safety_read_snapshot(void)
{
    safety_status_t out = {0};
    uint32_t attempt = 0u;
    bool consistent = false;

#ifdef SAFETY_CTRL_TEST_HOOKS
    s_test_snap_attempts = 0u;
#endif
    for (attempt = 0u; attempt < SAFETY_SNAPSHOT_MAX_RETRIES; attempt++) {
#ifdef SAFETY_CTRL_TEST_HOOKS
        s_test_snap_attempts++;
#endif
        const uint32_t seq1 = s_snap_seq;
        SAFETY_DMB();
        if ((seq1 & 1u) == 0u) {
            const uint32_t idx = s_snap_idx;
            const safety_status_t copy = s_snap_buf[idx];
#ifdef SAFETY_CTRL_TEST_HOOKS
            if (s_test_snap_tear) {
                s_snap_seq = seq1 + 2u;
            } else if (s_test_snap_tear_left > 0u) {
                s_test_snap_tear_left--;
                s_snap_seq = seq1 + 2u;
            } else {
                /* No injected tear on this attempt. */
            }
#endif
            SAFETY_DMB();
            const uint32_t seq2 = s_snap_seq;
            if (seq1 == seq2) {
                out = copy;
                consistent = true;
                break;
            }
        }
    }

    if (!consistent) {
        /* ED-25: Defined safe fallback on bounded seqlock retry exhaustion */
        out.state = SAFETY_STATE_FAULT_OFF;
        out.fault_flags = SAFETY_FAULT_INTERNAL;
        out.lv_commanded = false;
    }
    return out;
}

/* ED-08: Drain request queue in one cycle with REQ_DISABLE taking precedence over REQ_ENABLE */
static void safety_drain_requests(safety_request_t *out_req, safety_source_t *out_src)
{
    safety_queue_item_t item;
    safety_request_t best_req = SAFETY_REQ_NONE;
    safety_source_t best_src = SAFETY_SRC_INTERNAL;
    uint32_t i = 0u;

    for (i = 0u; i < SAFETY_CTRL_QUEUE_DEPTH; i++) {
        if (!safety_req_pop(&item)) {
            break;
        }
        if (item.req == SAFETY_REQ_DISABLE) {
            best_req = SAFETY_REQ_DISABLE;
            best_src = item.src;
        } else if (best_req != SAFETY_REQ_DISABLE) {
            best_req = item.req;
            best_src = item.src;
        } else {
            /* Keep REQ_DISABLE precedence (ED-08) */
        }
    }
    *out_req = best_req;
    *out_src = best_src;
}

static bool safety_eval_runtime_selftest(uint32_t now_ms, bool *out_ram_ok)
{
    bool fault = false;
    bool pending = false;
    uint32_t start_ms = 0u;
    bool ok = true;

    safety_sm3_read_bool_acc(&s_rt_st_pending_sm3, &pending, &ok);
    safety_sm3_read_acc(&s_rt_st_start_ms_sm3, &start_ms, &ok);
    *out_ram_ok = ok;

    if (ok) {
        const selftest_result_t r = selftest_if_runtime_status();
        switch (r) {
            case SELFTEST_PASS:
                safety_sm3_write_bool(&s_rt_st_pending_sm3, false);
                break;
            case SELFTEST_PENDING:
                if (!pending) {
                    safety_sm3_write_bool(&s_rt_st_pending_sm3, true);
                    safety_sm3_write(&s_rt_st_start_ms_sm3, now_ms);
                } else if ((uint32_t)(now_ms - start_ms) >= SAFETY_T_RUNTIME_SELFTEST_MS) {
                    fault = true;
                } else {
                    /* Still within runtime self-test timeout */
                }
                break;
            case SELFTEST_FAIL:
            default:
                fault = true;
                break;
        }
    }
    return fault;
}

void safety_ctrl_init(const safety_ctrl_cfg_t *cfg)
{
    const uint32_t now_ms = time_if_ms();
    safety_status_t init_snap = {0};

    /* TSR-01 / ED-11: Preset PD3 latch low before enabling output mode */
    lv_output_init_safe();
    const bool gpio_ok = lv_output_verify_config_boot(false);

    const bool cfg_ok = lv_sm_init(&s_sm, cfg, now_ms);
    const bool init_valid = cfg_ok && gpio_ok;
    if (!init_valid) {
        lv_sm_force_internal_fault(&s_sm, now_ms);
    }

    watchdog_gate_init(&s_wg, now_ms);
    program_flow_init(&s_pf);
    safety_sm3_write(&s_seq_sm3, 0u);
    safety_sm3_write_bool(&s_init_valid_sm3, init_valid);
    safety_sm3_write(&s_last_gpio_chk_ms_sm3, now_ms);
    safety_sm3_write_bool(&s_rt_st_pending_sm3, false);
    safety_sm3_write(&s_rt_st_start_ms_sm3, now_ms);
    safety_queues_reset();

    s_snap_idx = 0u;
    s_snap_seq = 0u;
#ifdef SAFETY_CTRL_TEST_HOOKS
    s_test_snap_tear = false;
    s_test_snap_tear_left = 0u;
    s_test_snap_attempts = 0u;
#endif
    init_snap.state = lv_sm_get_state(&s_sm);
    init_snap.fault_flags = lv_sm_get_fault_flags(&s_sm);
    init_snap.last_cycle_ms = now_ms;
    init_snap.in_startup_grace = init_valid;
    s_snap_buf[0] = init_snap;
    s_snap_buf[1] = init_snap;
    SAFETY_DMB();
    s_sup_bound = false;
    s_sup_handle.slot_token = 0u;
    s_sup_checkin_fail_count = 0u;
    s_queues_ready = true;
}

safety_bind_status_t safety_ctrl_bind_supervision_handle(supervision_handle_t handle)
{
    safety_bind_status_t status = SAFETY_BIND_OK;

    if (osal_scheduler_started()) {
        status = SAFETY_BIND_ERR_SCHEDULER_STARTED;
    } else if (handle.slot_token == 0u) {
        status = SAFETY_BIND_ERR_INVALID_HANDLE;
    } else if (s_sup_bound) {
        status = SAFETY_BIND_ERR_ALREADY_BOUND;
    } else {
        s_sup_handle = handle;
        s_sup_bound = true;
        status = SAFETY_BIND_OK;
    }
    return status;
}

bool safety_ctrl_request(safety_request_t req, safety_source_t src)
{
    bool ok = false;

    if ((req == SAFETY_REQ_ENABLE) || (req == SAFETY_REQ_DISABLE)) {
        ok = safety_req_push(req, src);
    }
    return ok;
}

bool safety_ctrl_clear_fault(safety_source_t src)
{
    return safety_req_push(SAFETY_REQ_CLEAR_FAULT, src);
}

bool safety_ctrl_set_unlock(bool unlocked, safety_source_t src)
{
    return safety_req_push(unlocked ? SAFETY_REQ_UNLOCK : SAFETY_REQ_LOCK, src);
}

bool safety_ctrl_monitor_verdict(const supervision_verdict_t *verdict)
{
    return safety_mon_push(verdict);
}

safety_state_t safety_ctrl_get_state(void)
{
    return safety_read_snapshot().state;
}

uint32_t safety_ctrl_sequence(void)
{
    return safety_read_snapshot().sequence;
}

safety_status_t safety_ctrl_get_status(void)
{
    return safety_read_snapshot();
}

void safety_ctrl_step(void)
{
    if (s_queues_ready) {
        lv_sm_inputs_t in = {0};
        lv_sm_outputs_t out = {0};
        watchdog_monitor_status_t mon_st = {0};
        watchdog_eval_t wg_out = {0};
        safety_status_t snap = {0};
        safety_mon_item_t mon_item;
        uint32_t seq = 0u;
        uint32_t last_gpio_ms = 0u;
        uint32_t mon_i = 0u;
        bool init_valid = false;
        bool ctrl_ram_ok = true;
        bool rt_st_ram_ok = false;
        bool mon_peek_ok = false;
        bool flow_ok = false;
        bool pre_ok = false;
        bool refreshed = false;

        /* Step 0: cycle begin, timestamp, sequence counter */
        program_flow_mark(&s_pf, PF_STEP_CYCLE_BEGIN);
        in.now_ms = time_if_ms();
        safety_sm3_read_acc(&s_seq_sm3, &seq, &ctrl_ram_ok);
        safety_sm3_read_bool_acc(&s_init_valid_sm3, &init_valid, &ctrl_ram_ok);
        safety_sm3_read_acc(&s_last_gpio_chk_ms_sm3, &last_gpio_ms, &ctrl_ram_ok);
        if (ctrl_ram_ok) {
            seq++;
            safety_sm3_write(&s_seq_sm3, seq);
        }

        /* Step 1: sample inputs + periodic GPIO_SM_0 + runtime self-test */
        program_flow_mark(&s_pf, PF_STEP_SAMPLE_INPUTS);
        in.selftest_passed = selftest_if_passed();
        in.runtime_selftest_fault = safety_eval_runtime_selftest(in.now_ms, &rt_st_ram_ok);
        in.vbat_io_ok = vbat_if_get_mv(&in.vbat_mv, &in.vbat_sample_seq, &in.vbat_valid);

        in.inv_telemetry_present = inverter_if_telemetry_present();
        in.inv_is_disabled = inverter_if_is_disabled_state();
        in.inv_fault_active = inverter_if_fault_active();

#if (SAFETY_CTRL_BOARD_REV_D != 0)
        in.revd_available = revd_if_available();
        in.ov_fault_io_ok = true;
        in.lv_sense_io_ok = false;
        in.lv_out_valid = false;
        in.lv_out_mv = 0u;
        in.lv_sample_seq = 0u;
        if (in.revd_available) {
            vbat_telemetry_snapshot_t vtel = {0};
            in.ov_fault_io_ok = ov_fault_if_active(&in.ov_fault_active);
            if (vbat_telemetry_get(&vtel) == VBAT_TEL_OK) {
                in.lv_sense_io_ok = true;
                in.lv_out_valid = vtel.valid && vtel.lv_out_valid;
                in.lv_out_mv = vtel.lv_out_mv;
                in.lv_sample_seq = vtel.sample_seq;
            }
        }
#endif

        if (ctrl_ram_ok &&
            ((uint32_t)(in.now_ms - last_gpio_ms) >= SAFETY_GPIO_VERIFY_PERIOD_MS)) {
            safety_sm3_write(&s_last_gpio_chk_ms_sm3, in.now_ms);
            in.gpio_sm0_fault = !lv_output_verify_config(lv_sm_get_lv_cmd(&s_sm));
        }

        /* Step 2: drain monitor queue (WP2-FR-08: bounded by depth 4 for provable WCET) & requests (ED-08) */
        program_flow_mark(&s_pf, PF_STEP_DRAIN_QUEUES);
        for (mon_i = 0u; mon_i < SAFETY_CTRL_MON_QUEUE_DEPTH; mon_i++) {
            if (!safety_mon_pop(&mon_item)) {
                break;
            }
            watchdog_gate_record_verdict(&s_wg, &mon_item);
        }
        safety_drain_requests(&in.req, &in.req_src);

        mon_peek_ok = watchdog_gate_peek_monitor(&s_wg, in.now_ms, &mon_st);
        in.monitor_fresh_pass = mon_peek_ok && mon_st.fresh_pass;
        in.supervision_fault = mon_peek_ok && mon_st.supervision_fault;
        in.grace_expired_fault = mon_peek_ok && mon_st.grace_expired;
        in.internal_fault = (!ctrl_ram_ok) || (!init_valid) || (!rt_st_ram_ok) || (!mon_peek_ok);

        /* Steps 3 & 4: evaluate state machine (marks SM_FAULT_EVAL + SM_TRANSITION) */
        lv_sm_step(&s_sm, &s_pf, &in, &out);
        if (out.request_inv_disable) {
            if (inverter_if_send_disable()) {
                lv_sm_mark_disable_sent(&s_sm);
            }
        }

        /* Step 5: single PD3 output write per cycle (ED-08) */
        program_flow_mark(&s_pf, PF_STEP_APPLY_OUTPUT);
        lv_output_set(out.lv_cmd);

        /* Step 6 (FINAL GATED STEP, ED-23): evaluate IWDG gate (marks PF_STEP_WDG_EVAL) */
        pre_ok = out.ram_ok && (!in.internal_fault);
        watchdog_gate_eval(&s_wg, &s_pf, in.now_ms, lv_sm_get_state(&s_sm), pre_ok, &wg_out);

        /* Verify & reset 7-step flow signature BEFORE IWDG refresh (ED-23, WP2-FR-02) */
        flow_ok = program_flow_verify_and_reset(&s_pf);

        if ((!flow_ok) || (!pre_ok) || (!wg_out.ram_ok)) {
            lv_sm_force_internal_fault(&s_sm, in.now_ms);
            lv_output_set(false);
        } else if (wg_out.allow_refresh) {
            iwdg_if_refresh();
            watchdog_gate_mark_refreshed(&s_wg, in.now_ms);
            refreshed = true;
        } else {
            /* Gate passed but decimated (< 50 ms), or gate withheld */
        }

        /* Supervision liveness check-in (contracts v1.2): non-blocking, never alters LV SM */
        if (s_sup_bound) {
            if (supervision_checkin_safety(s_sup_handle, seq, in.now_ms) != SUPERVISION_OK) {
                s_sup_checkin_fail_count++;
            }
        } else {
            s_sup_checkin_fail_count++;
        }

        /* Publish RO double-buffered seqlock snapshot OUTSIDE flow signature (ED-23, ED-25) */
        snap.state = lv_sm_get_state(&s_sm);
        snap.fault_flags = lv_sm_get_fault_flags(&s_sm);
        snap.last_refusal = s_sm.last_refusal;
        snap.vbat_mv = in.vbat_mv;
        snap.vbat_sample_seq = in.vbat_sample_seq;
        snap.sequence = seq;
        snap.last_cycle_ms = in.now_ms;
        snap.last_monitor_report_ms = wg_out.last_monitor_report_ms;
        snap.supervision_checkin_fail_count = s_sup_checkin_fail_count;
        snap.vbat_valid = in.vbat_io_ok && in.vbat_valid;
        snap.lv_commanded = lv_sm_get_lv_cmd(&s_sm);
        snap.unlocked = lv_sm_get_unlocked(&s_sm);
#if (SAFETY_CTRL_BOARD_REV_D != 0)
        snap.revd_available = in.revd_available;
#else
        snap.revd_available = false;
#endif
        snap.shutdown_timed_out = lv_sm_get_shutdown_timed_out(&s_sm);
        snap.monitor_has_reported = wg_out.monitor_has_reported;
        snap.monitor_pass = wg_out.monitor_pass;
        snap.in_startup_grace = wg_out.in_grace;
        snap.iwdg_refreshed_last_cycle = refreshed;
        safety_publish_snapshot(&snap);
    }
}

#ifdef SAFETY_CTRL_TEST_HOOKS
void safety_ctrl_test_corrupt_seq(void)             { s_seq_sm3.inv ^= 1u; }
void safety_ctrl_test_corrupt_wg(void)              { s_wg.monitor_pass.inv ^= 1u; }
void safety_ctrl_test_corrupt_wg_last_refresh(void) { s_wg.last_refresh_ms.inv ^= 1u; }
void safety_ctrl_test_corrupt_sm(void)              { s_sm.state_sm3.inv ^= 1u; }
void safety_ctrl_test_corrupt_cfg(void)             { s_sm.cfg.allowed_sources_mask ^= 0x02u; }
void safety_ctrl_test_corrupt_pf(void)              { s_pf.sig_sm3.inv ^= 1u; }
void safety_ctrl_test_corrupt_vbat_sm3(void)        { s_sm.vbat_oor_count_sm3.inv ^= 1u; }
void safety_ctrl_test_corrupt_vbat_seq_sm3(void)    { s_sm.last_vbat_seq_sm3.inv ^= 1u; }
void safety_ctrl_test_corrupt_rt_st_sm3(void)       { s_rt_st_pending_sm3.inv ^= 1u; }
#if (SAFETY_CTRL_BOARD_REV_D != 0)
void safety_ctrl_test_corrupt_plaus_sm3(void)       { s_sm.plaus_active_sm3.inv ^= 1u; }
#endif
void safety_ctrl_test_inject_invalid_state(void)    { safety_sm3_write(&s_sm.state_sm3, 99u); }
void safety_ctrl_test_set_snap_seq_odd(bool odd)    { s_snap_seq = odd ? (s_snap_seq | 1u) : (s_snap_seq & ~1u); }
void safety_ctrl_test_set_snap_tear(bool tear)      { s_test_snap_tear = tear; }
void safety_ctrl_test_set_snap_tear_left(uint32_t n) { s_test_snap_tear_left = n; }
void safety_ctrl_test_clear_snap_attempts(void)    { s_test_snap_attempts = 0u; }
uint32_t safety_ctrl_test_snap_attempts(void)       { return s_test_snap_attempts; }
#endif
