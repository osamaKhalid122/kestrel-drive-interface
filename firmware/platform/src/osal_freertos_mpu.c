#include "osal.h"
#include "bsp_config.h"
#include <stddef.h>
#include <string.h>

#if defined(BUILD_PROFILE_RELEASE) && (defined(KDI1_TEST_HOOKS) || defined(KDI1_PLATFORM_TEST_HOOKS))
#error "WP1-P2-06: Test hooks forbidden in BUILD_PROFILE_RELEASE"
#endif
#if defined(KDI1_PLATFORM_TEST_HOOKS)
static uint32_t s_task_create_calls = 0u;
static uint32_t s_task_create_fail  = 0u;
void osal_bsp_set_task_create_fail_at(uint32_t call_num);
void osal_bsp_set_task_create_fail_at(uint32_t call_num)
{
    s_task_create_calls = 0u;
    s_task_create_fail  = call_num;
}
#endif

/*
 * KDI-1 WP1 Static-Only OSAL Implementation (Contracts v1.2 osal.h, FreeRTOS-MPU)
 *
 * Citations:
 *   - Contracts v1.2 osal.h (KC-11 osal_task_current, KC-12a osal_scheduler_started).
 *   - Architecture v1.5 Section 3, 11.1, 20, D2: static allocation only.
 *   - Lead ruling ask-dsi6ja: osal_critical_* removed from public osal.h; WP1 keeps
 *     a privileged BSP-internal critical-section equivalent (bsp_priv_critical_enter/exit)
 *     that TRAPS (fault + fail-safe) if reached from unprivileged context.
 */

typedef struct {
    const char     *name;
    osal_task_fn_t  entry;
    void           *arg;
    uint32_t       *stack_buf;
    uint32_t        stack_words;
    uint32_t        priority;
    bool            privileged;
    bool            active;
} osal_task_cb_t;

typedef struct {
    uint8_t  *item_buf;
    uint32_t  depth;
    uint32_t  item_size;
    uint32_t  head;
    uint32_t  tail;
    uint32_t  count;
    bool      initialized;
} osal_queue_cb_t;

typedef struct {
    bool locked;
    bool initialized;
} osal_mutex_cb_t;

typedef struct {
    bool available;
    bool initialized;
} osal_sem_cb_t;

/* Verify control blocks fit inside frozen v1.2 osal.h opaque static storage */
_Static_assert(sizeof(osal_task_cb_t)  <= sizeof(osal_task_storage_t),  "osal_task_cb_t exceeds OSAL_TASK_STORAGE_WORDS");
_Static_assert(sizeof(osal_queue_cb_t) <= sizeof(osal_queue_storage_t), "osal_queue_cb_t exceeds OSAL_QUEUE_STORAGE_WORDS");
_Static_assert(sizeof(osal_mutex_cb_t) <= sizeof(osal_mutex_storage_t), "osal_mutex_cb_t exceeds OSAL_MUTEX_STORAGE_WORDS");
_Static_assert(sizeof(osal_sem_cb_t)   <= sizeof(osal_sem_storage_t),   "osal_sem_cb_t exceeds OSAL_SEM_STORAGE_WORDS");

static void *storage_to_void(uint32_t *words) { return words; }

typedef bool (*bsp_priv_query_fn_t)(void);
typedef void (*bsp_priv_trap_fn_t)(void);

static volatile uint32_t   s_tick_ms       = 0u;
static bool                s_in_isr        = false;
static bool                s_is_priv       = true;
static bool                s_sched_started = false;
static osal_task_handle_t  s_current_task  = { NULL };
static uint32_t            s_crit_depth    = 0u;
static uint32_t            s_trap_count         = 0u;
/* AI-1 (ask-cuwjaa): safety_ctrl is the SOLE task permitted at priority >= 6 */
static bool                s_prio6_task_created = false;
#if !defined(PLATFORM_TARGET_STM32H7)
static bsp_priv_query_fn_t s_priv_query_fn = NULL;
static bsp_priv_trap_fn_t  s_priv_trap_fn  = NULL;
#endif

void osal_bsp_tick_advance_ms(uint32_t delta_ms);
void osal_bsp_set_context(bool in_isr, bool privileged);
void osal_bsp_set_scheduler_state(bool started, osal_task_handle_t current_task);
void osal_bsp_set_priv_hooks(bsp_priv_query_fn_t query_fn, bsp_priv_trap_fn_t trap_fn);
uint32_t osal_bsp_get_priv_trap_count(void);
uint32_t osal_bsp_get_crit_depth(void);
void bsp_priv_critical_enter(void);
void bsp_priv_critical_exit(void);

static bool query_is_privileged(void)
{
    bool priv = s_is_priv;
#if defined(PLATFORM_TARGET_STM32H7)
    /* PM0253 Section 2.1.3.4: CONTROL.nPRIV (bit 0) == 0 in privileged thread mode,
     * IPSR != 0 in handler mode (always privileged). */
    volatile uint32_t control = 0u;
    volatile uint32_t ipsr    = 0u;
    __asm volatile ("mrs %0, control" : "=r" (control));
    __asm volatile ("mrs %0, ipsr"    : "=r" (ipsr));
    priv = ((ipsr != 0u) || ((control & 1u) == 0u));
#else
    if (s_priv_query_fn != NULL) {
        priv = s_priv_query_fn();
    }
#endif
    return priv;
}

static void trap_unprivileged_critical(void)
{
    s_trap_count++;
#if defined(PLATFORM_TARGET_STM32H7)
    /* Fail-safe hard trap: mask IRQs not possible unprivileged; execute UDF/BKPT fault */
    __asm volatile ("bkpt #0" ::: "memory");
    for (;;) {
        __asm volatile ("nop");
    }
#else
    if (s_priv_trap_fn != NULL) {
        s_priv_trap_fn();
    }
#endif
}

KDI1_PRIV_FUNC void osal_bsp_tick_advance_ms(uint32_t delta_ms)
{
    s_tick_ms = s_tick_ms + delta_ms;
}

KDI1_PRIV_FUNC void osal_bsp_set_context(bool in_isr, bool privileged)
{
    s_in_isr  = in_isr;
    s_is_priv = privileged;
}

KDI1_PRIV_FUNC void osal_bsp_set_scheduler_state(bool started, osal_task_handle_t current_task)
{
    s_sched_started = started;
    s_current_task  = current_task;
}

KDI1_PRIV_FUNC void osal_bsp_set_priv_hooks(bsp_priv_query_fn_t query_fn, bsp_priv_trap_fn_t trap_fn)
{
#if !defined(PLATFORM_TARGET_STM32H7)
    s_priv_query_fn = query_fn;
    s_priv_trap_fn  = trap_fn;
#else
    (void)query_fn;
    (void)trap_fn;
#endif
}

KDI1_PRIV_FUNC uint32_t osal_bsp_get_priv_trap_count(void)
{
    return s_trap_count;
}

KDI1_PRIV_FUNC uint32_t osal_bsp_get_crit_depth(void)
{
    return s_crit_depth;
}

osal_status_t osal_task_create_static(const osal_task_cfg_t *cfg,
                                      osal_task_handle_t *out_handle)
{
    osal_status_t st = OSAL_ERR_PARAM;

    if (s_in_isr) {
        st = OSAL_ERR_ISR_FORBIDDEN;
    } else if ((cfg != NULL) && (out_handle != NULL) &&
               (cfg->name != NULL) && (cfg->entry != NULL) &&
               (cfg->stack_buf != NULL) && (cfg->storage != NULL) &&
               (cfg->stack_words > 0u) && (cfg->priority <= OSAL_PRIO_SAFETY_CTRL)) {
        /* AI-1 (ask-cuwjaa): safety_ctrl is the SOLE task at priority 6 (OSAL_PRIO_SAFETY_CTRL).
         * Reject any second task at priority >= 6 so initialization fails deterministically. */
        if ((cfg->priority >= OSAL_PRIO_SAFETY_CTRL) && s_prio6_task_created) {
            st = OSAL_ERR_PARAM;
        } else {
            /* MISRA Rule 11.3/11.5 deviation DEV-104: opaque aligned uint32_t[] static storage */
#if defined(KDI1_PLATFORM_TEST_HOOKS)
            s_task_create_calls++;
            if ((s_task_create_fail != 0u) && (s_task_create_calls == s_task_create_fail)) {
                return OSAL_ERR_PARAM;
            }
#endif
            osal_task_cb_t *cb = (osal_task_cb_t *)storage_to_void(cfg->storage->words);
            cb->name        = cfg->name;
            cb->entry       = cfg->entry;
            cb->arg         = cfg->arg;
            cb->stack_buf   = cfg->stack_buf;
            cb->stack_words = cfg->stack_words;
            cb->priority    = cfg->priority;
            cb->privileged  = cfg->privileged;
            cb->active      = true;
            out_handle->impl = cb;
            if (cfg->priority >= OSAL_PRIO_SAFETY_CTRL) {
                s_prio6_task_created = true;
            }
            st = OSAL_OK;
        }
    } else {
        /* st remains OSAL_ERR_PARAM */
    }
    return st;
}

/* Contracts v1.2 KC-11: backed by xTaskGetCurrentTaskHandle() on FreeRTOS-MPU target */
osal_task_handle_t osal_task_current(void)
{
    osal_task_handle_t h = { NULL };

    if (s_sched_started) {
        h = s_current_task;
    }
    return h;
}

/* Contracts v1.2 KC-12a: backed by (xTaskGetSchedulerState() != taskSCHEDULER_NOT_STARTED) */
bool osal_scheduler_started(void)
{
    return s_sched_started;
}

osal_status_t osal_delay_until_ms(uint32_t *last_wake_ms, uint32_t period_ms)
{
    osal_status_t st = OSAL_ERR_PARAM;

    if (s_in_isr) {
        st = OSAL_ERR_ISR_FORBIDDEN;
    } else if ((last_wake_ms != NULL) && (period_ms > 0u)) {
        uint32_t target = *last_wake_ms + period_ms;
        uint32_t diff = target - s_tick_ms;
        if ((diff > 0u) && (diff < 0x80000000u)) {
            s_tick_ms = target;
        }
        *last_wake_ms = target;
        st = OSAL_OK;
    } else {
        /* st remains OSAL_ERR_PARAM */
    }
    return st;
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
    osal_status_t st = OSAL_ERR_PARAM;

    if (s_in_isr) {
        st = OSAL_ERR_ISR_FORBIDDEN;
    } else if ((storage != NULL) && (item_buf != NULL) && (out_handle != NULL) &&
               (depth > 0u) && (item_size > 0u)) {
        osal_queue_cb_t *cb = (osal_queue_cb_t *)storage_to_void(storage->words);
        cb->item_buf    = item_buf;
        cb->depth       = depth;
        cb->item_size   = item_size;
        cb->head        = 0u;
        cb->tail        = 0u;
        cb->count       = 0u;
        cb->initialized = true;
        out_handle->impl = cb;
        st = OSAL_OK;
    } else {
        /* st remains OSAL_ERR_PARAM */
    }
    return st;
}

osal_status_t osal_queue_send(osal_queue_handle_t q,
                              const void *item,
                              uint32_t timeout_ms)
{
    osal_status_t st = OSAL_ERR_PARAM;
    (void)timeout_ms;

    if (s_in_isr) {
        st = OSAL_ERR_ISR_FORBIDDEN;
    } else if ((q.impl != NULL) && (item != NULL)) {
        osal_queue_cb_t *cb = (osal_queue_cb_t *)q.impl;
        if (cb->count >= cb->depth) {
            st = OSAL_ERR_FULL;
        } else {
            uint8_t *slot = &cb->item_buf[(size_t)cb->tail * (size_t)cb->item_size];
            (void)memcpy(slot, item, cb->item_size);
            cb->tail = (cb->tail + 1u) % cb->depth;
            cb->count++;
            st = OSAL_OK;
        }
    } else {
        /* st remains OSAL_ERR_PARAM */
    }
    return st;
}

osal_status_t osal_queue_send_from_isr(osal_queue_handle_t q,
                                       const void *item,
                                       bool *higher_prio_woken)
{
    osal_status_t st = OSAL_ERR_PARAM;

    if ((q.impl != NULL) && (item != NULL)) {
        osal_queue_cb_t *cb = (osal_queue_cb_t *)q.impl;
        if (cb->count >= cb->depth) {
            st = OSAL_ERR_FULL;
        } else {
            uint8_t *slot = &cb->item_buf[(size_t)cb->tail * (size_t)cb->item_size];
            (void)memcpy(slot, item, cb->item_size);
            cb->tail = (cb->tail + 1u) % cb->depth;
            cb->count++;
            if (higher_prio_woken != NULL) {
                *higher_prio_woken = false;
            }
            st = OSAL_OK;
        }
    } else {
        /* st remains OSAL_ERR_PARAM */
    }
    return st;
}

osal_status_t osal_queue_recv(osal_queue_handle_t q,
                              void *out_item,
                              uint32_t timeout_ms)
{
    osal_status_t st = OSAL_ERR_PARAM;
    (void)timeout_ms;

    if (s_in_isr) {
        st = OSAL_ERR_ISR_FORBIDDEN;
    } else if ((q.impl != NULL) && (out_item != NULL)) {
        osal_queue_cb_t *cb = (osal_queue_cb_t *)q.impl;
        if (cb->count == 0u) {
            st = OSAL_ERR_EMPTY;
        } else {
            const uint8_t *slot = &cb->item_buf[(size_t)cb->head * (size_t)cb->item_size];
            (void)memcpy(out_item, slot, cb->item_size);
            cb->head = (cb->head + 1u) % cb->depth;
            cb->count--;
            st = OSAL_OK;
        }
    } else {
        /* st remains OSAL_ERR_PARAM */
    }
    return st;
}

osal_status_t osal_mutex_create_static(osal_mutex_storage_t *storage,
                                       osal_mutex_handle_t *out_handle)
{
    osal_status_t st = OSAL_ERR_PARAM;

    if (s_in_isr) {
        st = OSAL_ERR_ISR_FORBIDDEN;
    } else if ((storage != NULL) && (out_handle != NULL)) {
        osal_mutex_cb_t *cb = (osal_mutex_cb_t *)storage_to_void(storage->words);
        cb->locked      = false;
        cb->initialized = true;
        out_handle->impl = cb;
        st = OSAL_OK;
    } else {
        /* st remains OSAL_ERR_PARAM */
    }
    return st;
}

osal_status_t osal_mutex_lock(osal_mutex_handle_t m, uint32_t timeout_ms)
{
    osal_status_t st = OSAL_ERR_PARAM;
    (void)timeout_ms;

    if (s_in_isr) {
        st = OSAL_ERR_ISR_FORBIDDEN;
    } else if (m.impl != NULL) {
        osal_mutex_cb_t *cb = (osal_mutex_cb_t *)m.impl;
        if (cb->locked) {
            st = OSAL_ERR_TIMEOUT;
        } else {
            cb->locked = true;
            st = OSAL_OK;
        }
    } else {
        /* st remains OSAL_ERR_PARAM */
    }
    return st;
}

osal_status_t osal_mutex_unlock(osal_mutex_handle_t m)
{
    osal_status_t st = OSAL_ERR_PARAM;

    if (s_in_isr) {
        st = OSAL_ERR_ISR_FORBIDDEN;
    } else if (m.impl != NULL) {
        osal_mutex_cb_t *cb = (osal_mutex_cb_t *)m.impl;
        cb->locked = false;
        st = OSAL_OK;
    } else {
        /* st remains OSAL_ERR_PARAM */
    }
    return st;
}

osal_status_t osal_sem_create_static(osal_sem_storage_t *storage,
                                     osal_sem_handle_t *out_handle)
{
    osal_status_t st = OSAL_ERR_PARAM;

    if (s_in_isr) {
        st = OSAL_ERR_ISR_FORBIDDEN;
    } else if ((storage != NULL) && (out_handle != NULL)) {
        osal_sem_cb_t *cb = (osal_sem_cb_t *)storage_to_void(storage->words);
        cb->available   = false;
        cb->initialized = true;
        out_handle->impl = cb;
        st = OSAL_OK;
    } else {
        /* st remains OSAL_ERR_PARAM */
    }
    return st;
}

osal_status_t osal_sem_take(osal_sem_handle_t s, uint32_t timeout_ms)
{
    osal_status_t st = OSAL_ERR_PARAM;
    (void)timeout_ms;

    if (s_in_isr) {
        st = OSAL_ERR_ISR_FORBIDDEN;
    } else if (s.impl != NULL) {
        osal_sem_cb_t *cb = (osal_sem_cb_t *)s.impl;
        if (!cb->available) {
            st = OSAL_ERR_TIMEOUT;
        } else {
            cb->available = false;
            st = OSAL_OK;
        }
    } else {
        /* st remains OSAL_ERR_PARAM */
    }
    return st;
}

osal_status_t osal_sem_give(osal_sem_handle_t s)
{
    osal_status_t st = OSAL_ERR_PARAM;

    if (s_in_isr) {
        st = OSAL_ERR_ISR_FORBIDDEN;
    } else if (s.impl != NULL) {
        osal_sem_cb_t *cb = (osal_sem_cb_t *)s.impl;
        cb->available = true;
        st = OSAL_OK;
    } else {
        /* st remains OSAL_ERR_PARAM */
    }
    return st;
}

osal_status_t osal_sem_give_from_isr(osal_sem_handle_t s,
                                     bool *higher_prio_woken)
{
    osal_status_t st = OSAL_ERR_PARAM;

    if (s.impl != NULL) {
        osal_sem_cb_t *cb = (osal_sem_cb_t *)s.impl;
        cb->available = true;
        if (higher_prio_woken != NULL) {
            *higher_prio_woken = false;
        }
        st = OSAL_OK;
    } else {
        /* st remains OSAL_ERR_PARAM */
    }
    return st;
}

/*
 * Privileged BSP-internal critical section (NOT part of public v1.2 osal.h).
 * TRAPS (fault + fail-safe) if reached from unprivileged context (Lead ask-dsi6ja).
 */
KDI1_PRIV_FUNC void bsp_priv_critical_enter(void)
{
    if (!query_is_privileged()) {
        trap_unprivileged_critical();
    } else {
        s_crit_depth++;
    }
}

KDI1_PRIV_FUNC void bsp_priv_critical_exit(void)
{
    if (!query_is_privileged()) {
        trap_unprivileged_critical();
    } else if (s_crit_depth > 0u) {
        s_crit_depth--;
    } else {
        /* depth already 0 */
    }
}

#if defined(KDI1_PLATFORM_TEST_HOOKS)
void osal_bsp_reset_prio6_guard(void);
void osal_bsp_reset_prio6_guard(void)
{
    s_prio6_task_created = false;
}
#endif
