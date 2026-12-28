#if defined(BUILD_PROFILE_RELEASE) && defined(KDI1_SUPERVISION_TEST_HOOKS)
#error "KDI1_SUPERVISION_TEST_HOOKS is forbidden in BUILD_PROFILE_RELEASE"
#endif
#include "host_wp1_wp2_stubs.h"

#include <stddef.h>
#include <string.h>

static bool                       s_sched_started;
static osal_task_handle_t         s_cur_task;
static uint32_t                   s_tick_ms;
static bool                       s_task_create_fail;
static uint32_t                   s_delay_calls;
static uint32_t                   s_delay_limit;
static uint32_t                   s_task_token;

static safety_status_t            s_sc_status;

static supervision_verdict_t      s_vq[HOST_VERDICT_Q_DEPTH];
static uint32_t                   s_vq_head;
static uint32_t                   s_vq_tail;
static uint32_t                   s_vq_count;
static bool                       s_vq_force_full;

static bool                       s_led_state[2u];
static uint32_t                   s_led_calls;

static supervision_reset_reason_t s_reset_reason;
static uint32_t                   s_ext_gpio_raw;
static uint32_t                   s_uptime_ms;

static bool                       s_in_isr;
static uint32_t                   s_svc_safety_calls;
static uint32_t                   s_svc_qm_calls;
static uint32_t                   s_svc_snap_calls;
static bool                       s_svc_snap_fail;
static bool                       s_clk_plausible;

void host_stubs_reset(void)
{
    s_sched_started = false;
    s_cur_task.impl = NULL;
    s_tick_ms = 0u;
    s_task_create_fail = false;
    s_delay_calls = 0u;
    s_delay_limit = 0u;
    s_task_token = 1u;

    (void)memset(&s_sc_status, 0, sizeof(s_sc_status));
    s_sc_status.state = SAFETY_STATE_SAFE_OFF;
    s_sc_status.sequence = 1u;

    (void)memset(s_vq, 0, sizeof(s_vq));
    s_vq_head = 0u;
    s_vq_tail = 0u;
    s_vq_count = 0u;
    s_vq_force_full = false;

    s_led_state[0u] = false;
    s_led_state[1u] = false;
    s_led_calls = 0u;

    (void)memset(&s_reset_reason, 0, sizeof(s_reset_reason));
    s_ext_gpio_raw = 0u;
    s_uptime_ms = 0u;

    s_in_isr = false;
    s_svc_safety_calls = 0u;
    s_svc_qm_calls = 0u;
    s_svc_snap_calls = 0u;
    s_svc_snap_fail = false;
    s_clk_plausible = true;
}

void host_osal_set_scheduler_started(bool started) { s_sched_started = started; }
void host_osal_set_current_task(osal_task_handle_t h) { s_cur_task = h; }
void host_osal_set_tick_ms(uint32_t ms) { s_tick_ms = ms; }
void host_osal_set_task_create_fail(bool fail) { s_task_create_fail = fail; }
void host_osal_set_delay_ticks_limit(uint32_t max_calls) { s_delay_limit = max_calls; }
uint32_t host_osal_get_delay_calls(void) { return s_delay_calls; }

bool osal_scheduler_started(void) { return s_sched_started; }
osal_task_handle_t osal_task_current(void) { return s_cur_task; }
uint32_t osal_tick_ms(void) { return s_tick_ms; }

osal_status_t osal_task_create_static(const osal_task_cfg_t *cfg,
                                      osal_task_handle_t *out_handle)
{
    if (s_task_create_fail || (cfg == NULL) || (cfg->storage == NULL) || (out_handle == NULL)) {
        return OSAL_ERR_PARAM;
    }
    s_task_token++;
    out_handle->impl = cfg->storage;
    return OSAL_OK;
}

osal_status_t osal_delay_until_ms(uint32_t *last_wake_ms, uint32_t period_ms)
{
    if (last_wake_ms != NULL) {
        *last_wake_ms += period_ms;
        s_tick_ms = *last_wake_ms;
    }
    s_delay_calls++;
    if ((s_delay_limit > 0u) && (s_delay_calls >= s_delay_limit)) {
        s_sched_started = false;
    }
    return OSAL_OK;
}

osal_status_t osal_mutex_create_static(osal_mutex_storage_t *storage,
                                       osal_mutex_handle_t *out_handle)
{
    if ((storage == NULL) || (out_handle == NULL)) {
        return OSAL_ERR_PARAM;
    }
    storage->words[0u] = 0u;
    out_handle->impl = storage;
    return OSAL_OK;
}

osal_status_t osal_mutex_lock(osal_mutex_handle_t handle, uint32_t timeout_ms)
{
    osal_mutex_storage_t *st = (osal_mutex_storage_t *)handle.impl;
    if ((st == NULL) || (timeout_ms == OSAL_WAIT_FOREVER)) {
        return OSAL_ERR_PARAM;
    }
    if (st->words[0u] != 0u) {
        return OSAL_ERR_TIMEOUT;
    }
    st->words[0u] = 1u;
    return OSAL_OK;
}

osal_status_t osal_mutex_unlock(osal_mutex_handle_t handle)
{
    osal_mutex_storage_t *st = (osal_mutex_storage_t *)handle.impl;
    if (st == NULL) {
        return OSAL_ERR_PARAM;
    }
    st->words[0u] = 0u;
    return OSAL_OK;
}

void host_safety_ctrl_set_sequence(uint32_t seq) { s_sc_status.sequence = seq; }
void host_safety_ctrl_set_state(safety_state_t state) { s_sc_status.state = state; }
void host_safety_ctrl_set_status(const safety_status_t *st)
{
    if (st != NULL) {
        s_sc_status = *st;
    }
}

uint32_t safety_ctrl_sequence(void) { return s_sc_status.sequence; }
safety_state_t safety_ctrl_get_state(void) { return s_sc_status.state; }
safety_status_t safety_ctrl_get_status(void) { return s_sc_status; }

bool host_verdict_q_push(const supervision_verdict_t *v)
{
    if (s_vq_force_full || (v == NULL) || (s_vq_count >= HOST_VERDICT_Q_DEPTH)) {
        return false;
    }
    s_vq[s_vq_head] = *v;
    s_vq_head = (s_vq_head + 1u) % HOST_VERDICT_Q_DEPTH;
    s_vq_count++;
    return true;
}

bool host_verdict_q_pop(supervision_verdict_t *out)
{
    if ((out == NULL) || (s_vq_count == 0u)) {
        return false;
    }
    *out = s_vq[s_vq_tail];
    s_vq_tail = (s_vq_tail + 1u) % HOST_VERDICT_Q_DEPTH;
    s_vq_count--;
    return true;
}

uint32_t host_verdict_q_count(void) { return s_vq_count; }
void host_verdict_q_set_full(bool full) { s_vq_force_full = full; }

void host_led_set(supervision_led_id_t led, bool on)
{
    if (led == SUPERVISION_LED_HEARTBEAT) {
        s_led_state[0u] = on;
    } else if (led == SUPERVISION_LED_CAN_ACT) {
        s_led_state[1u] = on;
    }
    s_led_calls++;
}

bool host_led_get(supervision_led_id_t led)
{
    return (led == SUPERVISION_LED_HEARTBEAT) ? s_led_state[0u] : s_led_state[1u];
}

uint32_t host_led_call_count(void) { return s_led_calls; }

void host_bsp_set_reset_reason(const supervision_reset_reason_t *rr)
{
    if (rr != NULL) {
        s_reset_reason = *rr;
    }
}

void host_bsp_set_ext_gpio_raw(uint32_t raw) { s_ext_gpio_raw = raw; }
void host_bsp_set_uptime_ms(uint32_t ms) { s_uptime_ms = ms; }
supervision_reset_reason_t host_bsp_get_reset_reason(void) { return s_reset_reason; }
uint32_t host_bsp_get_ext_gpio_raw(void) { return s_ext_gpio_raw; }
uint32_t host_bsp_get_uptime_ms(void) { return s_uptime_ms; }

void host_svc_set_in_isr(bool in_isr) { s_in_isr = in_isr; }
bool host_svc_in_isr(void) { return s_in_isr; }
uint32_t host_svc_safety_calls(void) { return s_svc_safety_calls; }
uint32_t host_svc_qm_calls(void) { return s_svc_qm_calls; }
uint32_t host_svc_snap_calls(void) { return s_svc_snap_calls; }
void host_svc_set_snap_fail(bool fail) { s_svc_snap_fail = fail; }
bool host_svc_read_priv_snapshot_trampoline(supervision_priv_snapshot_t *out)
{
    s_svc_snap_calls++;
    if (s_svc_snap_fail) { return false; }
    return supervision_svc_read_priv_snapshot_handler(out);
}

supervision_status_t host_svc_checkin_safety_trampoline(supervision_handle_t handle,
                                                        uint32_t seq,
                                                        uint32_t now_ms)
{
    s_svc_safety_calls++;
    return supervision_svc_checkin_safety_handler(handle,
                                                  seq,
                                                  now_ms,
                                                  osal_task_current(),
                                                  s_in_isr);
}

supervision_status_t host_svc_checkin_qm_trampoline(supervision_qm_task_id_t task_id,
                                                    uint32_t seq,
                                                    uint32_t now_ms)
{
    s_svc_qm_calls++;
    return supervision_svc_checkin_qm_handler(task_id, seq, now_ms, s_in_isr);
}

void host_clk_set_plausible(bool ok) { s_clk_plausible = ok; }
bool host_clk_check_sysclk_vs_lsi(void) { return s_clk_plausible; }
