#include "supervision_if.h"
#include "contract_stubs.h"

#include <string.h>

#define STUB_SAFETY_TASK_COUNT  (3u)
#define STUB_QM_TASK_COUNT      (2u)
#define STUB_LOG_RING_CAP       (8u)
#define STUB_TOKEN_BASE         (0x5A000001u)

typedef struct {
    bool               bound;
    uint32_t           token;
    osal_task_handle_t owner;
    uint32_t           checkin_count;
} stub_safety_slot_t;

static supervision_verdict_t   s_verdict;
static stub_safety_slot_t      s_safety_slots[STUB_SAFETY_TASK_COUNT];
static uint32_t                s_qm_checkin_counts[STUB_QM_TASK_COUNT];
static supervision_log_level_t s_log_level = SUPERVISION_LOG_INFO;
static supervision_log_entry_t s_log_ring[STUB_LOG_RING_CAP];
static uint32_t                s_log_head = 0u;
static uint32_t                s_log_tail = 0u;
static uint32_t                s_log_count = 0u;

void supervision_stub_reset(void)
{
    (void)memset(&s_verdict, 0, sizeof(s_verdict));
    s_verdict.pass_enc = SUPERVISION_PASS_ENC_FALSE;
    (void)memset(s_safety_slots, 0, sizeof(s_safety_slots));
    (void)memset(s_qm_checkin_counts, 0, sizeof(s_qm_checkin_counts));
    (void)memset(s_log_ring, 0, sizeof(s_log_ring));
    s_log_level = SUPERVISION_LOG_INFO;
    s_log_head = 0u;
    s_log_tail = 0u;
    s_log_count = 0u;
}

void supervision_stub_set_verdict(const supervision_verdict_t *v)
{
    if (v != NULL) {
        s_verdict = *v;
    }
}

uint32_t supervision_stub_safety_checkin_count(supervision_safety_task_id_t task_id)
{
    if ((uint32_t)task_id >= STUB_SAFETY_TASK_COUNT) {
        return 0u;
    }
    return s_safety_slots[(uint32_t)task_id].checkin_count;
}

uint32_t supervision_stub_qm_checkin_count(supervision_qm_task_id_t task_id)
{
    if ((uint32_t)task_id >= STUB_QM_TASK_COUNT) {
        return 0u;
    }
    return s_qm_checkin_counts[(uint32_t)task_id];
}

supervision_status_t supervision_register_safety_task(supervision_safety_task_id_t task_id,
                                                      osal_task_handle_t owner_task,
                                                      supervision_handle_t *out_handle)
{
    uint32_t idx;

    if ((out_handle == NULL) || (owner_task.impl == NULL)) {
        return SUPERVISION_ERR_PARAM;
    }
    if (osal_scheduler_started()) {
        return SUPERVISION_ERR_UNAUTHORIZED;
    }
    idx = (uint32_t)task_id;
    if (idx >= STUB_SAFETY_TASK_COUNT) {
        return SUPERVISION_ERR_INVALID_TASK;
    }
    if (s_safety_slots[idx].bound) {
        return SUPERVISION_ERR_UNAUTHORIZED;
    }
    s_safety_slots[idx].bound = true;
    s_safety_slots[idx].token = STUB_TOKEN_BASE + idx;
    s_safety_slots[idx].owner = owner_task;
    s_safety_slots[idx].checkin_count = 0u;
    out_handle->slot_token = s_safety_slots[idx].token;
    return SUPERVISION_OK;
}

supervision_status_t supervision_checkin_safety(supervision_handle_t handle,
                                                uint32_t seq,
                                                uint32_t now_ms)
{
    uint32_t idx;

    (void)seq;
    (void)now_ms;
    if (handle.slot_token < STUB_TOKEN_BASE) {
        return SUPERVISION_ERR_UNAUTHORIZED;
    }
    idx = handle.slot_token - STUB_TOKEN_BASE;
    if ((idx >= STUB_SAFETY_TASK_COUNT) || (!s_safety_slots[idx].bound)) {
        return SUPERVISION_ERR_UNAUTHORIZED;
    }
    if (osal_task_current().impl != s_safety_slots[idx].owner.impl) {
        return SUPERVISION_ERR_UNAUTHORIZED;
    }
    s_safety_slots[idx].checkin_count += 1u;
    return SUPERVISION_OK;
}

supervision_status_t supervision_checkin_qm(supervision_qm_task_id_t task_id,
                                            uint32_t seq,
                                            uint32_t now_ms)
{
    (void)seq;
    (void)now_ms;
    if ((uint32_t)task_id >= STUB_QM_TASK_COUNT) {
        return SUPERVISION_ERR_INVALID_TASK;
    }
    s_qm_checkin_counts[(uint32_t)task_id] += 1u;
    return SUPERVISION_OK;
}

supervision_status_t supervision_get_latest_verdict(supervision_verdict_t *out_verdict)
{
    if (out_verdict == NULL) {
        return SUPERVISION_ERR_PARAM;
    }
    *out_verdict = s_verdict;
    return SUPERVISION_OK;
}

uint32_t supervision_get_qm_degradation(void)
{
    return s_verdict.degraded_qm_mask;
}

supervision_status_t supervision_led_set_pattern(supervision_led_id_t led,
                                                 supervision_led_pattern_t pattern)
{
    (void)pattern;
    if ((led != SUPERVISION_LED_HEARTBEAT) && (led != SUPERVISION_LED_CAN_ACT)) {
        return SUPERVISION_ERR_PARAM;
    }
    return SUPERVISION_OK;
}

supervision_status_t supervision_log_write(supervision_log_level_t level,
                                           uint32_t now_ms,
                                           const char *msg)
{
    supervision_log_entry_t *slot;
    uint32_t len;

    if (msg == NULL) {
        return SUPERVISION_ERR_PARAM;
    }
    if ((uint32_t)level > (uint32_t)s_log_level) {
        return SUPERVISION_OK;
    }
    slot = &s_log_ring[s_log_tail];
    slot->timestamp_ms = now_ms;
    slot->level = level;
    len = 0u;
    while ((len < SUPERVISION_LOG_MAX_MSG_BYTES) && (msg[len] != '\0')) {
        slot->msg[len] = msg[len];
        len += 1u;
    }
    slot->msg[len] = '\0';
    slot->msg_len = len;
    s_log_tail = (s_log_tail + 1u) % STUB_LOG_RING_CAP;
    if (s_log_count < STUB_LOG_RING_CAP) {
        s_log_count += 1u;
    } else {
        s_log_head = (s_log_head + 1u) % STUB_LOG_RING_CAP;
    }
    return SUPERVISION_OK;
}

supervision_status_t supervision_log_set_level(supervision_log_level_t level)
{
    if ((uint32_t)level > (uint32_t)SUPERVISION_LOG_DEBUG) {
        return SUPERVISION_ERR_PARAM;
    }
    s_log_level = level;
    return SUPERVISION_OK;
}

supervision_log_level_t supervision_log_get_level(void)
{
    return s_log_level;
}

supervision_status_t supervision_log_read(supervision_log_entry_t *out_entry)
{
    if (out_entry == NULL) {
        return SUPERVISION_ERR_PARAM;
    }
    if (s_log_count == 0u) {
        return SUPERVISION_ERR_EMPTY;
    }
    *out_entry = s_log_ring[s_log_head];
    s_log_head = (s_log_head + 1u) % STUB_LOG_RING_CAP;
    s_log_count -= 1u;
    return SUPERVISION_OK;
}
