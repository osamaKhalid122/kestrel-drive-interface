/*
 * KDI-1 WP4 CAN: host-test fakes. See wp4_host_stubs.h.
 * bsp_pd2 models the WP1 caller check: only the can_inv task may drive PD2. On the
 * host the test binary stands in for can_inv unless rejection is forced.
 */
#include "wp4_host_stubs.h"

#include <stddef.h>

#include "bsp_pd2.h"
#include "osal.h"
#include "supervision_if.h"
#include "fdcan_hw_host.h"
#include "drv_fdcan.h"
#include "can_inv_core.h"
#include "wp4_bsp_deps.h"
#if defined(CAN_INV_HOST_TEST) && defined(BUILD_PROFILE_RELEASE)
#error "CAN_INV_HOST_TEST hooks must not be compiled in a RELEASE build"
#endif

static void (*s_q_recv_hook)(void) = NULL;
static uint32_t s_q_recv_hook_at = 0u;
static uint32_t s_q_recv_count = 0u;

static safety_state_t s_state = SAFETY_STATE_SAFE_OFF;
static bool     s_pd2_standby = true;
static bool     s_pd2_reject = false;
static uint32_t s_pd2_writes = 0u;
static uint32_t s_pd2_rejects = 0u;
static uint32_t s_checkins = 0u;
static uint32_t s_last_seq = 0u;
static uint32_t s_checkin_rejects = 0u;
#define STUB_Q_MAX_DEPTH (16u)
#define STUB_Q_MAX_ITEM  (64u)
static uint8_t  s_q_items[STUB_Q_MAX_DEPTH][STUB_Q_MAX_ITEM];
static uint32_t s_q_head = 0u;
static uint32_t s_q_count = 0u;
static uint32_t s_q_depth = 0u;
static uint32_t s_q_item = 0u;
static bool     s_sched_started = false;
static uint32_t s_disable_requests = 0u;
static uint32_t s_tick = 0u;
static void (*s_delay_hook)(void) = NULL;
static bool     s_unlocked = true;
static uint32_t s_shutdown_calls = 0u;

void wp4_stub_reset(void)
{
    s_q_recv_hook = NULL;
    s_q_recv_hook_at = 0u;
    s_q_recv_count = 0u;
    s_state = SAFETY_STATE_SAFE_OFF;
    s_pd2_standby = true;
    s_pd2_reject = false;
    s_pd2_writes = 0u;
    s_pd2_rejects = 0u;
    s_checkins = 0u;
    s_last_seq = 0u;
    s_checkin_rejects = 0u;
    s_tick = 0u;
    s_sched_started = false;
    s_disable_requests = 0u;
    s_delay_hook = NULL;
    s_q_count = 0u;
    s_q_head = 0u;
    s_unlocked = true;
    s_shutdown_calls = 0u;
    fdcan_host_reset();
    drv_fdcan_test_reset_hw_fault();
    can_inv_test_reset_hw_fault();
}

void wp4_stub_set_safety_state(safety_state_t st)
{
    s_state = st;
}

uint32_t wp4_stub_pd2_write_count(void)
{
    return s_pd2_writes;
}

uint32_t wp4_stub_pd2_reject_count(void)
{
    return s_pd2_rejects;
}

void wp4_stub_pd2_force_reject(bool reject)
{
    s_pd2_reject = reject;
}

uint32_t wp4_stub_checkin_count(void)
{
    return s_checkins;
}

uint32_t wp4_stub_last_checkin_seq(void)
{
    return s_last_seq;
}

bool bsp_pd2_set_standby(bool standby)
{
    bool ok = false;

    if (s_pd2_reject) {
        s_pd2_rejects++;
    } else {
        s_pd2_standby = standby;
        s_pd2_writes++;
        ok = true;
    }
    return ok;
}

bool bsp_pd2_is_standby(void)
{
    return s_pd2_standby;
}

safety_state_t safety_ctrl_get_state(void)
{
    return s_state;
}

uint32_t osal_tick_ms(void)
{
    return s_tick;
}

osal_status_t osal_delay_until_ms(uint32_t *last_wake_ms, uint32_t period_ms)
{
    osal_status_t st = OSAL_ERR_PARAM;

    if ((last_wake_ms != NULL) && (period_ms != 0u)) {
        *last_wake_ms += period_ms;
        s_tick = *last_wake_ms;
        if (s_delay_hook != NULL) {
            s_delay_hook();
        }
        st = OSAL_OK;
    }
    return st;
}

supervision_status_t supervision_checkin_safety(supervision_handle_t handle,
                                                uint32_t seq,
                                                uint32_t now_ms)
{
    supervision_status_t st = SUPERVISION_ERR_UNAUTHORIZED;

    (void)now_ms;
    if (handle.slot_token == WP4_STUB_CAN_INV_TOKEN) {
        s_checkins++;
        s_last_seq = seq;
        st = SUPERVISION_OK;
    } else {
        s_checkin_rejects++;
    }
    return st;
}

uint32_t wp4_stub_checkin_reject_count(void)
{
    return s_checkin_rejects;
}

/* ---- OSAL queue, scheduler state and safety_ctrl_request fakes (Phase B) ---- */
#include <string.h>



void wp4_stub_set_scheduler_started(bool started)
{
    s_sched_started = started;
}

void wp4_stub_set_delay_hook(void (*hook)(void))
{
    s_delay_hook = hook;
}

uint32_t wp4_stub_disable_request_count(void)
{
    return s_disable_requests;
}

void wp4_stub_advance_tick(uint32_t ms)
{
    s_tick += ms;
}

bool osal_scheduler_started(void)
{
    return s_sched_started;
}

osal_status_t osal_queue_create_static(osal_queue_storage_t *storage,
                                       uint8_t *item_buf,
                                       uint32_t depth,
                                       uint32_t item_size,
                                       osal_queue_handle_t *out_handle)
{
    osal_status_t st = OSAL_ERR_PARAM;

    (void)storage;
    if ((item_buf != NULL) && (out_handle != NULL) && (depth > 0u) &&
        (depth <= STUB_Q_MAX_DEPTH) && (item_size > 0u) && (item_size <= STUB_Q_MAX_ITEM)) {
        s_q_head = 0u;
        s_q_count = 0u;
        s_q_depth = depth;
        s_q_item = item_size;
        out_handle->impl = (void *)s_q_items;
        st = OSAL_OK;
    }
    return st;
}

static osal_status_t stub_push(osal_queue_handle_t q, const void *item)
{
    osal_status_t st = OSAL_ERR_PARAM;

    if ((q.impl != NULL) && (item != NULL)) {
        if (s_q_count >= s_q_depth) {
            st = OSAL_ERR_FULL;
        } else {
            uint32_t tail = (s_q_head + s_q_count) % s_q_depth;
            (void)memcpy(s_q_items[tail], item, s_q_item);
            s_q_count++;
            st = OSAL_OK;
        }
    }
    return st;
}

osal_status_t osal_queue_send_from_isr(osal_queue_handle_t q,
                                       const void *item,
                                       bool *higher_prio_woken)
{
    if (higher_prio_woken != NULL) {
        *higher_prio_woken = false;
    }
    return stub_push(q, item);
}

osal_status_t osal_queue_recv(osal_queue_handle_t q,
                              void *out_item,
                              uint32_t timeout_ms)
{
    osal_status_t st = OSAL_ERR_PARAM;

    (void)timeout_ms;
    if ((q.impl != NULL) && (out_item != NULL)) {
        if (s_q_count == 0u) {
            st = OSAL_ERR_EMPTY;
        } else {
            (void)memcpy(out_item, s_q_items[s_q_head], s_q_item);
            s_q_head = (s_q_head + 1u) % s_q_depth;
            s_q_count--;
            st = OSAL_OK;
            s_q_recv_count++;
            if ((s_q_recv_hook != NULL) && (s_q_recv_count == s_q_recv_hook_at)) {
                s_q_recv_hook();
            }
        }
    }
    return st;
}

bool safety_ctrl_request(safety_request_t req, safety_source_t src)
{
    bool ok = false;

    if ((req == SAFETY_REQ_DISABLE) && (src == SAFETY_SRC_INTERNAL)) {
        s_disable_requests++;
        ok = true;
    }
    return ok;
}

/* ---- WP2 safety_ctrl status fake and WP1 bsp_fdcan_shutdown fake ---- */

void wp4_stub_set_unlocked(bool unlocked)
{
    s_unlocked = unlocked;
}

safety_status_t safety_ctrl_get_status(void)
{
    safety_status_t st;

    (void)memset(&st, 0, sizeof(st));
    st.state = s_state;
    st.unlocked = s_unlocked;
    return st;
}

/* WP1 hook stand-in: counts calls. The real WP1 SVC clears the FDCAN1 NVIC enables
 * and then RCC_APB1HENR.FDCANEN. */
void bsp_fdcan_shutdown(void)
{
    s_shutdown_calls++;
}

uint32_t wp4_stub_shutdown_count(void)
{
    return s_shutdown_calls;
}

void wp4_stub_set_queue_recv_hook(void (*hook)(void), uint32_t after_recvs)
{
    s_q_recv_hook = hook;
    s_q_recv_hook_at = after_recvs;
    s_q_recv_count = 0u;
}

uint32_t wp4_stub_queue_count(void)
{
    return s_q_count;
}
