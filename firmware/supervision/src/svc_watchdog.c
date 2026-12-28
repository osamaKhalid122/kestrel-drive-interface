#include "supervision_app.h"
#include "safety_ctrl.h"
#include "svc_ram_sm3.h"

#include <limits.h>
#include <stddef.h>

#define SVC_SAFETY_TASK_COUNT   (3u)
#define SVC_QM_TASK_COUNT       (2u)

#define SVC_SAFETY_IDX_SC       (0u)
#define SVC_SAFETY_IDX_CAN      (1u)
#define SVC_SAFETY_IDX_MON      (2u)

#define SVC_QM_IDX_ETH          (0u)
#define SVC_QM_IDX_SERVICE      (1u)

/*
 * WP7-13: High-Hamming-distance per-slot tokens (pairwise Hamming distance >= 16,
 * distinct from 0, UINT32_MAX, SUPERVISION_PASS_ENC_TRUE, SUPERVISION_PASS_ENC_FALSE).
 */
#define SVC_TOKEN_SC            (0x5C3A96C5u)
#define SVC_TOKEN_CAN           (0xA3C5693Au)
#define SVC_TOKEN_MON           (0x965AC3A5u)

typedef struct {
    uint32_t seq;
    uint32_t timestamp_ms;
    bool     valid;
} svc_checkin_rec_t;

typedef struct {
    volatile uint32_t gen;
    svc_checkin_rec_t rec;
} svc_checkin_slot_t;

/* WP7-13: RAM_SM_3-protected safety task binding (stored in .kdi1_supervision_priv) */
typedef struct {
    svc_sm3_u32_t      bound_sm3;
    svc_sm3_u32_t      token_sm3;
    osal_task_handle_t owner_task;
    osal_task_handle_t owner_task_dup;
} svc_safety_binding_t;

typedef struct {
    volatile uint32_t     gen;
    supervision_verdict_t verdict;
} svc_verdict_snap_t;

_Static_assert(sizeof(svc_verdict_snap_t) <= SUPERVISION_SNAPSHOT_MAX_BYTES,
               "supervision verdict snapshot exceeds 256 B bound");

static const uint32_t s_slot_tokens[SVC_SAFETY_TASK_COUNT] = {
    SVC_TOKEN_SC,
    SVC_TOKEN_CAN,
    SVC_TOKEN_MON
};

/*
 * WP7-03: Privileged supervision state (.kdi1_supervision_priv).
 * On STM32H7 target, WP1 MPU marks this section privileged-RW / unprivileged-NO-ACCESS
 * and seals bindings RO after osal_scheduler_started().
 */
static KDI1_SUPERVISION_PRIV_DATA svc_safety_binding_t s_safety_bindings[SVC_SAFETY_TASK_COUNT];
static KDI1_SUPERVISION_PRIV_DATA svc_checkin_slot_t   s_safety_slots[SVC_SAFETY_TASK_COUNT];
static KDI1_SUPERVISION_PRIV_DATA svc_checkin_slot_t   s_qm_slots[SVC_QM_TASK_COUNT];
static KDI1_SUPERVISION_PRIV_DATA uint32_t             s_spoof_count;
static KDI1_SUPERVISION_PRIV_DATA uint32_t             s_init_sealed;
static KDI1_SUPERVISION_PRIV_DATA svc_sm3_u32_t        s_monitor_handle_bound;
static KDI1_SUPERVISION_PRIV_DATA supervision_handle_t s_monitor_handle;

/*
 * WP7-03 / WP7-F-03: Monitor-owned RAM (.monitor_data), separate from WP2 .safety_snapshot.
 * Unprivileged QM readers have RO access to s_verdict_snap via supervision_get_latest_verdict().
 */
static KDI1_SUPERVISION_MON_DATA svc_verdict_snap_t          s_verdict_snap;
static KDI1_SUPERVISION_MON_DATA supervision_verdict_q_ops_t s_verdict_q_ops;
static KDI1_SUPERVISION_MON_DATA supervision_svc_ops_t       s_svc_ops;
static KDI1_SUPERVISION_MON_DATA supervision_clk_ops_t       s_clk_ops;
static KDI1_SUPERVISION_MON_DATA uint32_t                    s_queue_drop_count;

/* UM2331 RAM_SM_3 protected safety-critical supervision state */
static KDI1_SUPERVISION_MON_DATA svc_sm3_u32_t s_init_done;
static KDI1_SUPERVISION_MON_DATA svc_sm3_u32_t s_fail_latched;
static KDI1_SUPERVISION_MON_DATA svc_sm3_u32_t s_latched_fail_mask;
static KDI1_SUPERVISION_MON_DATA svc_sm3_u32_t s_verdict_seq;
static KDI1_SUPERVISION_MON_DATA svc_sm3_u32_t s_qm_deadline_ms;
static KDI1_SUPERVISION_MON_DATA svc_sm3_u32_t s_sc_last_seq;
static KDI1_SUPERVISION_MON_DATA svc_sm3_u32_t s_sc_slot_last_seq;
static KDI1_SUPERVISION_MON_DATA svc_sm3_u32_t s_sc_slot_seen;
static KDI1_SUPERVISION_MON_DATA svc_sm3_u32_t s_can_last_seq;
static KDI1_SUPERVISION_MON_DATA svc_sm3_u32_t s_can_seen;
static KDI1_SUPERVISION_MON_DATA svc_sm3_u32_t s_qm_last_seq[SVC_QM_TASK_COUNT];
static KDI1_SUPERVISION_MON_DATA svc_sm3_u32_t s_qm_seen[SVC_QM_TASK_COUNT];
static KDI1_SUPERVISION_MON_DATA svc_sm3_u32_t s_qm_last_progress_ms[SVC_QM_TASK_COUNT];

_Static_assert((sizeof(s_slot_tokens) / sizeof(s_slot_tokens[0u])) == SVC_SAFETY_TASK_COUNT, "s_slot_tokens size");
_Static_assert((sizeof(s_safety_slots) / sizeof(s_safety_slots[0u])) == SVC_SAFETY_TASK_COUNT, "s_safety_slots size");
_Static_assert((sizeof(s_safety_bindings) / sizeof(s_safety_bindings[0u])) == SVC_SAFETY_TASK_COUNT, "s_safety_bindings size");
_Static_assert((sizeof(s_qm_slots) / sizeof(s_qm_slots[0u])) == SVC_QM_TASK_COUNT, "s_qm_slots size");
_Static_assert((sizeof(s_qm_last_seq) / sizeof(s_qm_last_seq[0u])) == SVC_QM_TASK_COUNT, "s_qm_last_seq size");
_Static_assert((sizeof(s_qm_seen) / sizeof(s_qm_seen[0u])) == SVC_QM_TASK_COUNT, "s_qm_seen size");
_Static_assert((sizeof(s_qm_last_progress_ms) / sizeof(s_qm_last_progress_ms[0u])) == SVC_QM_TASK_COUNT, "s_qm_last_progress_ms size");

#if defined(KDI1_SUPERVISION_TEST_HOOKS)
static uint32_t s_test_verdict_tears;
static uint32_t s_test_slot_tears;
#endif

static void svc_inc_spoof_saturating(void)
{
    if (s_spoof_count < UINT32_MAX) {
        s_spoof_count++;
    }
}

static bool svc_is_in_isr(void)
{
    bool in_isr = false;

#if defined(__ARM_ARCH)
    uint32_t ipsr = 0u;
    /* DEV-702 / WP7-09: Cortex-M7 IPSR != 0 indicates Handler mode (ISR) */
    __asm__ volatile ("mrs %0, ipsr" : "=r"(ipsr));
    in_isr = (ipsr != 0u);
#else
    if (s_svc_ops.in_isr != NULL) {
        in_isr = s_svc_ops.in_isr();
    }
#endif
    return in_isr;
}

static bool svc_safety_task_idx(supervision_safety_task_id_t id, uint32_t *out_idx)
{
    bool ok = true;

    if (id == SUPERVISION_SAFETY_TASK_SAFETY_CTRL) {
        *out_idx = SVC_SAFETY_IDX_SC;
    } else if (id == SUPERVISION_SAFETY_TASK_CAN_INV) {
        *out_idx = SVC_SAFETY_IDX_CAN;
    } else if (id == SUPERVISION_SAFETY_TASK_MONITOR) {
        *out_idx = SVC_SAFETY_IDX_MON;
    } else {
        ok = false;
    }
    return ok;
}

static bool svc_qm_task_idx(supervision_qm_task_id_t id, uint32_t *out_idx)
{
    bool ok = true;

    if (id == SUPERVISION_QM_TASK_ETH_NET) {
        *out_idx = SVC_QM_IDX_ETH;
    } else if (id == SUPERVISION_QM_TASK_SERVICE) {
        *out_idx = SVC_QM_IDX_SERVICE;
    } else {
        ok = false;
    }
    return ok;
}

static bool svc_token_to_idx(uint32_t token, uint32_t *out_idx)
{
    bool ok = false;
    uint32_t i = 0u;

    for (i = 0u; i < (sizeof(s_slot_tokens) / sizeof(s_slot_tokens[0u])); i++) {
        if (token == s_slot_tokens[i]) {
            *out_idx = i;
            ok = true;
        }
    }
    return ok;
}

static bool svc_binding_is_valid_bound(uint32_t idx, uint32_t expected_token,
                                       osal_task_handle_t *out_owner)
{
    bool ok = true;
    bool is_bound = false;
    uint32_t tok = 0u;

    svc_sm3_read_bool_acc(&s_safety_bindings[idx].bound_sm3, &is_bound, &ok);
    svc_sm3_read_acc(&s_safety_bindings[idx].token_sm3, &tok, &ok);

    if ((!ok) || (!is_bound) || (tok != expected_token) ||
        (s_safety_bindings[idx].owner_task.impl == NULL) ||
        (s_safety_bindings[idx].owner_task.impl != s_safety_bindings[idx].owner_task_dup.impl)) {
        ok = false;
    } else if (out_owner != NULL) {
        *out_owner = s_safety_bindings[idx].owner_task;
    } else {
        /* caller only validates binding integrity */
    }
    return ok;
}

static void svc_slot_write(svc_checkin_slot_t *slot, uint32_t seq, uint32_t now_ms)
{
    const uint32_t next_odd = slot->gen + 1u;

    slot->gen = next_odd;
    svc_sm3_dmb();
    slot->rec.seq = seq;
    slot->rec.timestamp_ms = now_ms;
    slot->rec.valid = true;
    svc_sm3_dmb();
    slot->gen = next_odd + 1u;
}

static bool svc_slot_read(const svc_checkin_slot_t *slot, svc_checkin_rec_t *out)
{
    uint32_t attempt = 0u;
    bool ok = false;

    for (attempt = 0u; (attempt < SUPERVISION_SNAPSHOT_MAX_RETRIES) && (!ok); attempt++) {
        const uint32_t g1 = slot->gen;
        svc_sm3_dmb();
        if ((g1 & 1u) == 0u) {
            const svc_checkin_rec_t copy = slot->rec;
            svc_sm3_dmb();
            uint32_t g2 = slot->gen;
#if defined(KDI1_SUPERVISION_TEST_HOOKS)
            if (s_test_slot_tears > 0u) {
                s_test_slot_tears--;
                g2 = g1 + 2u;
            }
#endif
            if (g1 == g2) {
                *out = copy;
                ok = true;
            }
        }
    }
    return ok;
}

static void svc_verdict_snap_write(const supervision_verdict_t *v)
{
    const uint32_t next_odd = s_verdict_snap.gen + 1u;

    s_verdict_snap.gen = next_odd;
    svc_sm3_dmb();
    s_verdict_snap.verdict = *v;
    svc_sm3_dmb();
    s_verdict_snap.gen = next_odd + 1u;
}

/*
 * WP7-F-01: Privileged SVC handler exporting a read-only snapshot of .kdi1_supervision_priv.
 * Unprivileged tasks (including monitor) never read .kdi1_supervision_priv directly.
 */
bool supervision_svc_read_priv_snapshot_handler(supervision_priv_snapshot_t *out)
{
    bool ok = false;

    if (out != NULL) {
        uint32_t i = 0u;
        *out = (supervision_priv_snapshot_t){0};
        bool mon_bound = false;
        bool mon_sm3_ok = true;

        for (i = 0u; i < (sizeof(s_safety_slots) / sizeof(s_safety_slots[0u])); i++) {
            svc_checkin_rec_t rec;
            out->safety_binding_ok[i] = svc_binding_is_valid_bound(i, s_slot_tokens[i], NULL);
            if (svc_slot_read(&s_safety_slots[i], &rec) && rec.valid) {
                out->safety_slot[i].seq = rec.seq;
                out->safety_slot[i].timestamp_ms = rec.timestamp_ms;
                out->safety_slot[i].valid = true;
            } else {
                out->safety_slot[i].seq = 0u;
                out->safety_slot[i].timestamp_ms = 0u;
                out->safety_slot[i].valid = false;
            }
        }

        for (i = 0u; i < (sizeof(s_qm_slots) / sizeof(s_qm_slots[0u])); i++) {
            svc_checkin_rec_t rec;
            if (svc_slot_read(&s_qm_slots[i], &rec) && rec.valid) {
                out->qm_slot[i].seq = rec.seq;
                out->qm_slot[i].timestamp_ms = rec.timestamp_ms;
                out->qm_slot[i].valid = true;
            } else {
                out->qm_slot[i].seq = 0u;
                out->qm_slot[i].timestamp_ms = 0u;
                out->qm_slot[i].valid = false;
            }
        }

        svc_sm3_read_bool_acc(&s_monitor_handle_bound, &mon_bound, &mon_sm3_ok);
        out->monitor_handle_ok = mon_sm3_ok && mon_bound &&
                                 (s_monitor_handle.slot_token == SVC_TOKEN_MON);
        out->spoof_count = s_spoof_count;
        ok = true;
    }
    return ok;
}

static bool svc_read_priv_snapshot(supervision_priv_snapshot_t *out)
{
    bool ok = false;

    if (s_svc_ops.read_priv_snapshot != NULL) {
        ok = s_svc_ops.read_priv_snapshot(out);
    }
#if !defined(SUPERVISION_TARGET_STM32H7)
    else {
        ok = supervision_svc_read_priv_snapshot_handler(out);
    }
#endif
    return ok;
}

/*
 * WP7-09 / WP7-12 / KC-19: Evaluate a bound safety task check-in slot from privileged snapshot.
 * Requires valid RAM_SM_3 binding, valid seqlock read, fresh timestamp (<= 100 ms),
 * AND sequence advancing every 100 ms cycle once seen.
 */
static bool svc_eval_safety_slot(const supervision_priv_snapshot_t *snap,
                                 uint32_t slot_idx,
                                 svc_sm3_u32_t *sm3_last_seq,
                                 svc_sm3_u32_t *sm3_seen,
                                 uint32_t now_ms,
                                 bool *ram_ok)
{
    bool healthy = false;
    uint32_t last_seq = 0u;
    bool seen = false;

    svc_sm3_read_acc(sm3_last_seq, &last_seq, ram_ok);
    svc_sm3_read_bool_acc(sm3_seen, &seen, ram_ok);

    if (snap->safety_binding_ok[slot_idx] && snap->safety_slot[slot_idx].valid) {
        const uint32_t age_ms = (uint32_t)(now_ms - snap->safety_slot[slot_idx].timestamp_ms);
        const bool advanced = (!seen) || (snap->safety_slot[slot_idx].seq != last_seq);

        if (advanced && (age_ms <= SUPERVISION_SAFETY_DEADLINE_MS)) {
            svc_sm3_write(sm3_last_seq, snap->safety_slot[slot_idx].seq);
            svc_sm3_write_bool(sm3_seen, true);
            healthy = true;
        }
    }
    return healthy;
}

/*
 * KC-19 (Lead ruling (a)) + WP7-12:
 * Supervise safety_ctrl on BOTH safety_ctrl_sequence() advancing every cycle
 * AND its supervision_checkin_safety() slot deadline (100 ms). Either failing is FAIL.
 */
static bool svc_eval_safety_ctrl(const supervision_priv_snapshot_t *snap,
                                 uint32_t now_ms,
                                 bool *ram_ok)
{
    uint32_t last_seq = 0u;
    const uint32_t cur_seq = safety_ctrl_sequence();
    bool seq_ok = false;

    svc_sm3_read_acc(&s_sc_last_seq, &last_seq, ram_ok);
    if (cur_seq != last_seq) {
        svc_sm3_write(&s_sc_last_seq, cur_seq);
        seq_ok = true;
    }

    const bool slot_ok = svc_eval_safety_slot(snap,
                                              SVC_SAFETY_IDX_SC,
                                              &s_sc_slot_last_seq,
                                              &s_sc_slot_seen,
                                              now_ms,
                                              ram_ok);
    return seq_ok && slot_ok;
}

/*
 * WP7-09 + AC-W7-01:
 * Monitor slot must be bound (RAM_SM_3 intact), monitor handle bound, and
 * gross SYSCLK-vs-LSI plausibility check (if wired) must pass.
 */
static bool svc_eval_monitor(const supervision_priv_snapshot_t *snap)
{
    bool healthy = false;

    if (snap->monitor_handle_ok && snap->safety_binding_ok[SVC_SAFETY_IDX_MON]) {
        healthy = true;
        if (s_clk_ops.check_sysclk_vs_lsi != NULL) {
            healthy = s_clk_ops.check_sysclk_vs_lsi();
        }
    }
    return healthy;
}

static bool svc_eval_qm_task(const supervision_priv_snapshot_t *snap,
                             uint32_t qm_idx,
                             uint32_t now_ms,
                             uint32_t qm_deadline_ms,
                             bool *ram_ok)
{
    uint32_t last_seq = 0u;
    uint32_t last_prog_ms = 0u;
    bool seen = false;
    bool healthy = false;

    svc_sm3_read_acc(&s_qm_last_seq[qm_idx], &last_seq, ram_ok);
    svc_sm3_read_acc(&s_qm_last_progress_ms[qm_idx], &last_prog_ms, ram_ok);
    svc_sm3_read_bool_acc(&s_qm_seen[qm_idx], &seen, ram_ok);

    if (snap->qm_slot[qm_idx].valid) {
        if ((!seen) || (snap->qm_slot[qm_idx].seq != last_seq)) {
            svc_sm3_write(&s_qm_last_seq[qm_idx], snap->qm_slot[qm_idx].seq);
            svc_sm3_write(&s_qm_last_progress_ms[qm_idx], snap->qm_slot[qm_idx].timestamp_ms);
            svc_sm3_write_bool(&s_qm_seen[qm_idx], true);
            last_prog_ms = snap->qm_slot[qm_idx].timestamp_ms;
        }
        const uint32_t age_ms = (uint32_t)(now_ms - last_prog_ms);
        healthy = (age_ms <= qm_deadline_ms);
    } else {
        const uint32_t age_ms = (uint32_t)(now_ms - last_prog_ms);
        healthy = (age_ms <= qm_deadline_ms);
    }
    return healthy;
}

static void svc_update_heartbeat_led(bool safety_pass, uint32_t degraded_qm)
{
    const safety_state_t sc_state = safety_ctrl_get_state();

    if ((!safety_pass) || (sc_state == SAFETY_STATE_FAULT_OFF)) {
        (void)supervision_led_set_pattern(SUPERVISION_LED_HEARTBEAT, SUPERVISION_LED_FAST_BLINK);
    } else if (degraded_qm != SUPERVISION_MASK_NONE) {
        (void)supervision_led_set_pattern(SUPERVISION_LED_HEARTBEAT, SUPERVISION_LED_ON);
    } else {
        (void)supervision_led_set_pattern(SUPERVISION_LED_HEARTBEAT, SUPERVISION_LED_SLOW_BLINK);
    }
}

supervision_status_t supervision_init(const supervision_cfg_t *cfg, uint32_t now_ms)
{
    supervision_status_t st = SUPERVISION_ERR_UNAUTHORIZED;

    /* WP7-02: Refuse init after scheduler starts or on duplicate re-init */
    if ((!osal_scheduler_started()) && (s_init_sealed != SUPERVISION_PASS_ENC_TRUE)) {
        uint32_t i = 0u;
        uint32_t qm_dl = SUPERVISION_QM_DEADLINE_MS;
        uint32_t reset_mask = TELEMETRY_RST_NONE;
        const svc_checkin_slot_t zero_slot = { 0u, { 0u, 0u, false } };
        const svc_verdict_snap_t zero_snap = { 0u, { SUPERVISION_PASS_ENC_FALSE, 0u, now_ms, 0u, 0u } };

        s_verdict_snap = zero_snap;

        for (i = 0u; i < (sizeof(s_safety_slots) / sizeof(s_safety_slots[0u])); i++) {
            s_safety_slots[i] = zero_slot;
            svc_sm3_write_bool(&s_safety_bindings[i].bound_sm3, false);
            svc_sm3_write(&s_safety_bindings[i].token_sm3, 0u);
            s_safety_bindings[i].owner_task.impl = NULL;
            s_safety_bindings[i].owner_task_dup.impl = NULL;
        }
        for (i = 0u; i < (sizeof(s_qm_slots) / sizeof(s_qm_slots[0u])); i++) {
            s_qm_slots[i] = zero_slot;
        }

        s_spoof_count = 0u;
        s_queue_drop_count = 0u;
        s_monitor_handle.slot_token = 0u;
        svc_sm3_write_bool(&s_monitor_handle_bound, false);

        if (cfg != NULL) {
            if (cfg->qm_deadline_ms != 0u) {
                qm_dl = cfg->qm_deadline_ms;
            }
            s_verdict_q_ops = cfg->verdict_q_ops;
            s_svc_ops = cfg->svc_ops;
            s_clk_ops = cfg->clk_ops;
            svc_led_init(&cfg->led_ops);
            svc_telemetry_init(&cfg->bsp_ops);
            if (cfg->bsp_ops.get_reset_reason != NULL) {
                const supervision_reset_reason_t rr = cfg->bsp_ops.get_reset_reason();
                reset_mask = supervision_reset_reason_to_mask(&rr);
            }
        } else {
            s_verdict_q_ops.push_verdict = NULL;
            s_svc_ops.checkin_safety_svc = NULL;
            s_svc_ops.checkin_qm_svc = NULL;
            s_svc_ops.in_isr = NULL;
            s_svc_ops.read_priv_snapshot = NULL;
            s_clk_ops.check_sysclk_vs_lsi = NULL;
            svc_led_init(NULL);
            svc_telemetry_init(NULL);
        }

        svc_log_init(reset_mask, now_ms);

        svc_sm3_write_bool(&s_init_done, true);
        svc_sm3_write_bool(&s_fail_latched, false);
        svc_sm3_write(&s_latched_fail_mask, SUPERVISION_MASK_NONE);
        svc_sm3_write(&s_verdict_seq, 0u);
        svc_sm3_write(&s_qm_deadline_ms, qm_dl);
        svc_sm3_write(&s_sc_last_seq, safety_ctrl_sequence());
        svc_sm3_write(&s_sc_slot_last_seq, 0u);
        svc_sm3_write_bool(&s_sc_slot_seen, false);
        svc_sm3_write(&s_can_last_seq, 0u);
        svc_sm3_write_bool(&s_can_seen, false);

        for (i = 0u; i < (sizeof(s_qm_last_seq) / sizeof(s_qm_last_seq[0u])); i++) {
            svc_sm3_write(&s_qm_last_seq[i], 0u);
            svc_sm3_write_bool(&s_qm_seen[i], false);
            svc_sm3_write(&s_qm_last_progress_ms[i], now_ms);
        }

        s_init_sealed = SUPERVISION_PASS_ENC_TRUE;
        st = SUPERVISION_OK;
    }
    return st;
}

supervision_status_t supervision_bind_monitor_handle(const supervision_handle_t *handle)
{
    supervision_status_t st = SUPERVISION_ERR_PARAM;
    bool bound = false;
    bool ok = true;

    svc_sm3_read_bool_acc(&s_monitor_handle_bound, &bound, &ok);

    if ((handle == NULL) || (handle->slot_token == 0u)) {
        st = SUPERVISION_ERR_PARAM;
    } else if (osal_scheduler_started()) {
        st = SUPERVISION_ERR_UNAUTHORIZED;
    } else if ((!ok) || bound) {
        st = SUPERVISION_ERR_ALREADY_BOUND;
    } else {
        s_monitor_handle = *handle;
        svc_sm3_write_bool(&s_monitor_handle_bound, true);
        st = SUPERVISION_OK;
    }
    return st;
}

supervision_status_t supervision_register_safety_task(supervision_safety_task_id_t task_id,
                                                      osal_task_handle_t owner_task,
                                                      supervision_handle_t *out_handle)
{
    supervision_status_t st = SUPERVISION_ERR_PARAM;
    uint32_t idx = 0u;

    if ((out_handle != NULL) && (owner_task.impl != NULL) &&
        svc_safety_task_idx(task_id, &idx)) {
        bool already_bound = false;
        bool sm3_ok = true;

        svc_sm3_read_bool_acc(&s_safety_bindings[idx].bound_sm3, &already_bound, &sm3_ok);

        if (osal_scheduler_started()) {
            st = SUPERVISION_ERR_UNAUTHORIZED;
        } else if ((!sm3_ok) || already_bound) {
            st = SUPERVISION_ERR_ALREADY_BOUND;
        } else {
            const uint32_t tok = s_slot_tokens[idx];

            s_safety_bindings[idx].owner_task = owner_task;
            s_safety_bindings[idx].owner_task_dup = owner_task;
            svc_sm3_write(&s_safety_bindings[idx].token_sm3, tok);
            svc_sm3_write_bool(&s_safety_bindings[idx].bound_sm3, true);
            out_handle->slot_token = tok;
            st = SUPERVISION_OK;
        }
    }
    return st;
}

supervision_status_t supervision_svc_checkin_safety_handler(supervision_handle_t handle,
                                                            uint32_t seq,
                                                            uint32_t now_ms,
                                                            osal_task_handle_t caller,
                                                            bool in_isr)
{
    supervision_status_t st = SUPERVISION_ERR_UNAUTHORIZED;
    uint32_t idx = 0u;

    if ((!in_isr) && svc_token_to_idx(handle.slot_token, &idx)) {
        osal_task_handle_t owner = { NULL };

        if (svc_binding_is_valid_bound(idx, handle.slot_token, &owner) &&
            (caller.impl == owner.impl)) {
            svc_slot_write(&s_safety_slots[idx], seq, now_ms);
            st = SUPERVISION_OK;
        }
    }

    if (st != SUPERVISION_OK) {
        svc_inc_spoof_saturating();
    }
    return st;
}

supervision_status_t supervision_svc_checkin_qm_handler(supervision_qm_task_id_t task_id,
                                                        uint32_t seq,
                                                        uint32_t now_ms,
                                                        bool in_isr)
{
    supervision_status_t st = SUPERVISION_ERR_PARAM;
    uint32_t idx = 0u;

    if (in_isr) {
        svc_inc_spoof_saturating();
        st = SUPERVISION_ERR_UNAUTHORIZED;
    } else if (svc_qm_task_idx(task_id, &idx)) {
        svc_slot_write(&s_qm_slots[idx], seq, now_ms);
        st = SUPERVISION_OK;
    } else {
        st = SUPERVISION_ERR_PARAM;
    }
    return st;
}

/* WP7-03: Thin unprivileged v1.2 stubs trapping through WP1 SVC gateway */
supervision_status_t supervision_checkin_safety(supervision_handle_t handle,
                                                uint32_t seq,
                                                uint32_t now_ms)
{
    supervision_status_t st = SUPERVISION_ERR_UNAUTHORIZED;

    if (s_svc_ops.checkin_safety_svc != NULL) {
        st = s_svc_ops.checkin_safety_svc(handle, seq, now_ms);
    } else {
        st = supervision_svc_checkin_safety_handler(handle,
                                                    seq,
                                                    now_ms,
                                                    osal_task_current(),
                                                    svc_is_in_isr());
    }
    return st;
}

supervision_status_t supervision_checkin_qm(supervision_qm_task_id_t task_id,
                                            uint32_t seq,
                                            uint32_t now_ms)
{
    supervision_status_t st = SUPERVISION_ERR_PARAM;

    if (s_svc_ops.checkin_qm_svc != NULL) {
        st = s_svc_ops.checkin_qm_svc(task_id, seq, now_ms);
    } else {
        st = supervision_svc_checkin_qm_handler(task_id, seq, now_ms, svc_is_in_isr());
    }
    return st;
}

/* WP7-04: Match WP2 watchdog_gate.c (PASS requires failed_safety_mask == SUPERVISION_MASK_NONE) */
bool supervision_verdict_is_fresh(const supervision_verdict_t *verdict, uint32_t now_ms)
{
    bool fresh = false;

    if ((verdict != NULL) &&
        (verdict->pass_enc == SUPERVISION_PASS_ENC_TRUE) &&
        (verdict->failed_safety_mask == SUPERVISION_MASK_NONE)) {
        const uint32_t age_ms = (uint32_t)(now_ms - verdict->timestamp_ms);
        fresh = (age_ms <= SUPERVISION_VERDICT_MAX_AGE_MS);
    }
    return fresh;
}

supervision_status_t supervision_step(uint32_t now_ms)
{
    bool ram_ok = true;
    bool init_done = false;
    bool fail_latched = false;
    uint32_t latched_mask = SUPERVISION_MASK_NONE;
    uint32_t seq = 0u;
    uint32_t qm_dl = SUPERVISION_QM_DEADLINE_MS;
    uint32_t failed_safety = SUPERVISION_MASK_NONE;
    uint32_t degraded_qm = SUPERVISION_MASK_NONE;
    supervision_verdict_t verdict;
    supervision_status_t st = SUPERVISION_OK;

    svc_sm3_read_bool_acc(&s_init_done, &init_done, &ram_ok);
    svc_sm3_read_bool_acc(&s_fail_latched, &fail_latched, &ram_ok);
    svc_sm3_read_acc(&s_latched_fail_mask, &latched_mask, &ram_ok);
    svc_sm3_read_acc(&s_verdict_seq, &seq, &ram_ok);
    svc_sm3_read_acc(&s_qm_deadline_ms, &qm_dl, &ram_ok);

    {
        supervision_priv_snapshot_t priv_snap;

        if (!svc_read_priv_snapshot(&priv_snap)) {
            failed_safety |= SUPERVISION_MASK_MONITOR;
        } else {
            if (!svc_eval_safety_ctrl(&priv_snap, now_ms, &ram_ok)) {
                failed_safety |= SUPERVISION_MASK_SAFETY_CTRL;
            }
            if (!svc_eval_safety_slot(&priv_snap,
                                      SVC_SAFETY_IDX_CAN,
                                      &s_can_last_seq,
                                      &s_can_seen,
                                      now_ms,
                                      &ram_ok)) {
                failed_safety |= SUPERVISION_MASK_CAN_INV;
            }
            if (!svc_eval_monitor(&priv_snap)) {
                failed_safety |= SUPERVISION_MASK_MONITOR;
            }
            if (!svc_eval_qm_task(&priv_snap, SVC_QM_IDX_ETH, now_ms, qm_dl, &ram_ok)) {
                degraded_qm |= SUPERVISION_MASK_ETH_NET;
            }
            if (!svc_eval_qm_task(&priv_snap, SVC_QM_IDX_SERVICE, now_ms, qm_dl, &ram_ok)) {
                degraded_qm |= SUPERVISION_MASK_SERVICE;
            }
        }
    }

    if ((!ram_ok) || (!init_done)) {
        failed_safety |= SUPERVISION_MASK_MONITOR;
    }

    /* WP7-01 / AC-W7-03: Sticky FAIL latch — once any cycle fails, every verdict is FAIL */
    if ((failed_safety != SUPERVISION_MASK_NONE) || fail_latched) {
        const uint32_t combined_mask = failed_safety | latched_mask;
        svc_sm3_write_bool(&s_fail_latched, true);
        svc_sm3_write(&s_latched_fail_mask, combined_mask);
        failed_safety = combined_mask;
    }

    seq++;
    svc_sm3_write(&s_verdict_seq, seq);

    verdict.pass_enc = (failed_safety == SUPERVISION_MASK_NONE)
                           ? SUPERVISION_PASS_ENC_TRUE
                           : SUPERVISION_PASS_ENC_FALSE;
    verdict.sequence = seq;
    verdict.timestamp_ms = now_ms;
    verdict.failed_safety_mask = failed_safety;
    verdict.degraded_qm_mask = degraded_qm;

    svc_verdict_snap_write(&verdict);

    if (s_verdict_q_ops.push_verdict != NULL) {
        if (!s_verdict_q_ops.push_verdict(&verdict)) {
            s_queue_drop_count++;
            st = SUPERVISION_ERR_QUEUE_FULL;
        }
    }

    svc_update_heartbeat_led((verdict.pass_enc == SUPERVISION_PASS_ENC_TRUE), degraded_qm);
    svc_led_tick_100ms();

    return st;
}

supervision_status_t supervision_get_latest_verdict(supervision_verdict_t *out)
{
    supervision_status_t st = SUPERVISION_ERR_PARAM;

    if (out != NULL) {
        uint32_t attempt = 0u;
        bool ok = false;

        for (attempt = 0u; (attempt < SUPERVISION_SNAPSHOT_MAX_RETRIES) && (!ok); attempt++) {
            const uint32_t g1 = s_verdict_snap.gen;
            svc_sm3_dmb();
            if ((g1 & 1u) == 0u) {
                const supervision_verdict_t copy = s_verdict_snap.verdict;
                svc_sm3_dmb();
                uint32_t g2 = s_verdict_snap.gen;
#if defined(KDI1_SUPERVISION_TEST_HOOKS)
                if (s_test_verdict_tears > 0u) {
                    s_test_verdict_tears--;
                    g2 = g1 + 2u;
                }
#endif
                if (g1 == g2) {
                    *out = copy;
                    ok = true;
                }
            }
        }
        st = ok ? SUPERVISION_OK : SUPERVISION_ERR_EMPTY;
    }
    return st;
}

uint32_t supervision_get_spoof_count(void)
{
    supervision_priv_snapshot_t priv_snap;
    uint32_t count = UINT32_MAX;

    if (svc_read_priv_snapshot(&priv_snap)) {
        count = priv_snap.spoof_count;
    }
    return count;
}

uint32_t supervision_get_queue_drop_count(void)
{
    return s_queue_drop_count;
}

#if defined(KDI1_SUPERVISION_TEST_HOOKS)
void supervision_test_reset_state(void)
{
    s_init_sealed = 0u;
    s_test_verdict_tears = 0u;
    s_test_slot_tears = 0u;
}

void supervision_test_corrupt_sm3(uint32_t target)
{
    if (target == 0u) {
        s_init_done.inv ^= 1u;
    } else if (target == 1u) {
        s_init_done.val = 0x12345678u;
        s_init_done.inv = ~0x12345678u;
    } else if (target == 2u) {
        s_verdict_seq.inv ^= 0x80000000u;
    } else if (target == 3u) {
        s_monitor_handle_bound.inv ^= 1u;
    } else if (target == 4u) {
        s_safety_bindings[SVC_SAFETY_IDX_CAN].token_sm3.inv ^= 1u;
    } else if (target == 5u) {
        s_safety_bindings[SVC_SAFETY_IDX_CAN].owner_task_dup.impl = NULL;
    } else if (target == 6u) {
        s_fail_latched.inv ^= 1u;
    } else if (target == 7u) {
        s_safety_bindings[SVC_SAFETY_IDX_MON].bound_sm3.inv ^= 1u;
    } else if (target == 8u) {
        svc_sm3_write(&s_safety_bindings[SVC_SAFETY_IDX_CAN].token_sm3, 0x11111111u);
    } else if (target == 9u) {
        s_safety_bindings[SVC_SAFETY_IDX_CAN].owner_task.impl = NULL;
    } else {
        svc_sm3_write_bool(&s_init_done, false);
    }
}

void supervision_test_set_seqlock_gen(uint32_t gen)
{
    s_verdict_snap.gen = gen;
}

void supervision_test_inject_seqlock_tear(uint32_t verdict_tears, uint32_t slot_tears)
{
    s_test_verdict_tears = verdict_tears;
    s_test_slot_tears = slot_tears;
}

void supervision_test_set_slot_gen(uint32_t slot, uint32_t gen)
{
    if (slot == 0u) {
        s_safety_slots[SVC_SAFETY_IDX_CAN].gen = gen;
    } else {
        s_qm_slots[SVC_QM_IDX_ETH].gen = gen;
    }
}

void supervision_test_set_spoof_count(uint32_t count)
{
    s_spoof_count = count;
}
#endif
