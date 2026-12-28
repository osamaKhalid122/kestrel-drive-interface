#include "osal.h"
#include "contract_stubs.h"

#include <string.h>

#define STUB_POOL_CAP (16u)

typedef struct {
    uint8_t *buf;
    uint32_t depth;
    uint32_t item_size;
    uint32_t head;
    uint32_t tail;
    uint32_t count;
} stub_queue_t;

typedef struct {
    bool locked;
} stub_mutex_t;

typedef struct {
    bool given;
} stub_sem_t;

static uint32_t           s_tick_ms = 0u;
static osal_task_handle_t s_current_task = { NULL };
static bool               s_scheduler_started = false;
static stub_queue_t s_queues[STUB_POOL_CAP];
static uint32_t     s_queue_used = 0u;
static stub_mutex_t s_mutexes[STUB_POOL_CAP];
static uint32_t     s_mutex_used = 0u;
static stub_sem_t   s_sems[STUB_POOL_CAP];
static uint32_t     s_sem_used = 0u;

void osal_stub_reset(void)
{
    s_tick_ms = 0u;
    s_current_task.impl = NULL;
    s_scheduler_started = false;
    (void)memset(s_queues, 0, sizeof(s_queues));
    s_queue_used = 0u;
    (void)memset(s_mutexes, 0, sizeof(s_mutexes));
    s_mutex_used = 0u;
    (void)memset(s_sems, 0, sizeof(s_sems));
    s_sem_used = 0u;
}

void osal_stub_set_tick_ms(uint32_t tick_ms)
{
    s_tick_ms = tick_ms;
}

void osal_stub_advance_tick_ms(uint32_t delta_ms)
{
    s_tick_ms += delta_ms;
}

void osal_stub_set_current_task(osal_task_handle_t task)
{
    s_current_task = task;
}

void osal_stub_set_scheduler_started(bool started)
{
    s_scheduler_started = started;
}

osal_status_t osal_task_create_static(const osal_task_cfg_t *cfg,
                                      osal_task_handle_t *out_handle)
{
    if ((cfg == NULL) || (out_handle == NULL) || (cfg->entry == NULL) ||
        (cfg->stack_buf == NULL) || (cfg->storage == NULL) || (cfg->stack_words == 0u)) {
        return OSAL_ERR_PARAM;
    }
    (void)memset(cfg->storage, 0, sizeof(*cfg->storage));
    out_handle->impl = (void *)cfg->storage;
    return OSAL_OK;
}

osal_task_handle_t osal_task_current(void)
{
    return s_current_task;
}

bool osal_scheduler_started(void)
{
    return s_scheduler_started;
}

osal_status_t osal_delay_until_ms(uint32_t *last_wake_ms, uint32_t period_ms)
{
    if ((last_wake_ms == NULL) || (period_ms == 0u)) {
        return OSAL_ERR_PARAM;
    }
    *last_wake_ms += period_ms;
    s_tick_ms = *last_wake_ms;
    return OSAL_OK;
}

uint32_t osal_tick_ms(void)
{
    return s_tick_ms;
}

osal_status_t osal_queue_create_static(osal_queue_storage_t *storage,
                                       uint8_t *item_buf,
                                       uint32_t depth,
                                       uint32_t item_size,
                                       osal_queue_handle_t *out_handle)
{
    stub_queue_t *sq;

    if ((storage == NULL) || (item_buf == NULL) || (out_handle == NULL) ||
        (depth == 0u) || (item_size == 0u)) {
        return OSAL_ERR_PARAM;
    }
    if (s_queue_used >= STUB_POOL_CAP) {
        return OSAL_ERR_INTERNAL;
    }
    (void)memset(storage, 0, sizeof(*storage));
    sq = &s_queues[s_queue_used];
    s_queue_used += 1u;
    sq->buf = item_buf;
    sq->depth = depth;
    sq->item_size = item_size;
    sq->head = 0u;
    sq->tail = 0u;
    sq->count = 0u;
    out_handle->impl = (void *)sq;
    return OSAL_OK;
}

static osal_status_t stub_queue_push(osal_queue_handle_t q, const void *item)
{
    stub_queue_t *sq;
    uint32_t offset;

    if ((q.impl == NULL) || (item == NULL)) {
        return OSAL_ERR_PARAM;
    }
    sq = (stub_queue_t *)q.impl;
    if (sq->count >= sq->depth) {
        return OSAL_ERR_FULL;
    }
    offset = sq->tail * sq->item_size;
    (void)memcpy(&sq->buf[offset], item, (size_t)sq->item_size);
    sq->tail = (sq->tail + 1u) % sq->depth;
    sq->count += 1u;
    return OSAL_OK;
}

osal_status_t osal_queue_send(osal_queue_handle_t q,
                              const void *item,
                              uint32_t timeout_ms)
{
    (void)timeout_ms;
    return stub_queue_push(q, item);
}

osal_status_t osal_queue_send_from_isr(osal_queue_handle_t q,
                                       const void *item,
                                       bool *higher_prio_woken)
{
    if (higher_prio_woken != NULL) {
        *higher_prio_woken = false;
    }
    return stub_queue_push(q, item);
}

osal_status_t osal_queue_recv(osal_queue_handle_t q,
                              void *out_item,
                              uint32_t timeout_ms)
{
    stub_queue_t *sq;
    uint32_t offset;

    (void)timeout_ms;
    if ((q.impl == NULL) || (out_item == NULL)) {
        return OSAL_ERR_PARAM;
    }
    sq = (stub_queue_t *)q.impl;
    if (sq->count == 0u) {
        return OSAL_ERR_EMPTY;
    }
    offset = sq->head * sq->item_size;
    (void)memcpy(out_item, &sq->buf[offset], (size_t)sq->item_size);
    sq->head = (sq->head + 1u) % sq->depth;
    sq->count -= 1u;
    return OSAL_OK;
}

osal_status_t osal_mutex_create_static(osal_mutex_storage_t *storage,
                                       osal_mutex_handle_t *out_handle)
{
    stub_mutex_t *sm;

    if ((storage == NULL) || (out_handle == NULL)) {
        return OSAL_ERR_PARAM;
    }
    if (s_mutex_used >= STUB_POOL_CAP) {
        return OSAL_ERR_INTERNAL;
    }
    (void)memset(storage, 0, sizeof(*storage));
    sm = &s_mutexes[s_mutex_used];
    s_mutex_used += 1u;
    sm->locked = false;
    out_handle->impl = (void *)sm;
    return OSAL_OK;
}

osal_status_t osal_mutex_lock(osal_mutex_handle_t m, uint32_t timeout_ms)
{
    stub_mutex_t *sm;

    (void)timeout_ms;
    if (m.impl == NULL) {
        return OSAL_ERR_PARAM;
    }
    sm = (stub_mutex_t *)m.impl;
    if (sm->locked) {
        return OSAL_ERR_TIMEOUT;
    }
    sm->locked = true;
    return OSAL_OK;
}

osal_status_t osal_mutex_unlock(osal_mutex_handle_t m)
{
    stub_mutex_t *sm;

    if (m.impl == NULL) {
        return OSAL_ERR_PARAM;
    }
    sm = (stub_mutex_t *)m.impl;
    sm->locked = false;
    return OSAL_OK;
}

osal_status_t osal_sem_create_static(osal_sem_storage_t *storage,
                                     osal_sem_handle_t *out_handle)
{
    stub_sem_t *ss;

    if ((storage == NULL) || (out_handle == NULL)) {
        return OSAL_ERR_PARAM;
    }
    if (s_sem_used >= STUB_POOL_CAP) {
        return OSAL_ERR_INTERNAL;
    }
    (void)memset(storage, 0, sizeof(*storage));
    ss = &s_sems[s_sem_used];
    s_sem_used += 1u;
    ss->given = false;
    out_handle->impl = (void *)ss;
    return OSAL_OK;
}

osal_status_t osal_sem_take(osal_sem_handle_t s, uint32_t timeout_ms)
{
    stub_sem_t *ss;

    (void)timeout_ms;
    if (s.impl == NULL) {
        return OSAL_ERR_PARAM;
    }
    ss = (stub_sem_t *)s.impl;
    if (!ss->given) {
        return OSAL_ERR_TIMEOUT;
    }
    ss->given = false;
    return OSAL_OK;
}

osal_status_t osal_sem_give(osal_sem_handle_t s)
{
    stub_sem_t *ss;

    if (s.impl == NULL) {
        return OSAL_ERR_PARAM;
    }
    ss = (stub_sem_t *)s.impl;
    ss->given = true;
    return OSAL_OK;
}

osal_status_t osal_sem_give_from_isr(osal_sem_handle_t s,
                                     bool *higher_prio_woken)
{
    if (higher_prio_woken != NULL) {
        *higher_prio_woken = false;
    }
    return osal_sem_give(s);
}
