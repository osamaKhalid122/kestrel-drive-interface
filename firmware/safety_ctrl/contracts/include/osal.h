#ifndef KDI1_OSAL_H
#define KDI1_OSAL_H

/**
 * @file osal.h
 * @brief Frozen OSAL contract v1.2 for Kestrel Drive Interface (KDI-1).
 *
 * Ownership:
 *   - Sole OSAL header for KDI-1 firmware (Lead decision; architecture v1.5 D2).
 *   - Implemented by: WP1 Platform on FreeRTOS-MPU (static allocation only,
 *     configSUPPORT_DYNAMIC_ALLOCATION = 0; architecture v1.5 section 3, 20, D2).
 *   - Consumed by: WP2, WP3, WP4, WP5, WP6, WP7.
 *   - Freeze rule: changes require Firmware Lead approval.
 *
 * Rules:
 *   - Thin wrapper limited strictly to the kernel services used by architecture v1.5.
 *   - Static allocation only: callers provide all control-block and stack/item buffers.
 *   - Mutual exclusion for unprivileged tasks is ONLY via osal_mutex_*, osal_queue_*,
 *     osal_sem_*, or lock-free seqlocks / C11 atomics (KC-01 / CD-12).
 *     Interrupt-masking critical sections are a privileged-BSP-only facility owned by
 *     WP1 and are NOT part of this public contract (MSR BASEPRI is ignored in
 *     unprivileged Cortex-M7 Thread mode).
 *   - OSAL_WAIT_FOREVER is FORBIDDEN in safety-related tasks (safety_ctrl, can_inv,
 *     monitor); safety-related tasks MUST pass strictly bounded timeouts (KC-04 / CD-14).
 *   - No dynamic allocation, no recursion, stdint/stdbool types only (section 20).
 */

#include <stdbool.h>
#include <stdint.h>

/** @brief Tick rate defined by architecture v1.5 section 3 (configTICK_RATE_HZ = 1000). */
#define OSAL_TICK_RATE_HZ               (1000u)

/**
 * @brief Special timeout values for blocking OSAL calls.
 *
 * SAFETY RULE (KC-04 / CD-14): OSAL_WAIT_FOREVER is FORBIDDEN in safety_ctrl,
 * can_inv, and monitor. Only QM tasks (eth_net, service) may use OSAL_WAIT_FOREVER
 * where appropriate; safety tasks MUST use bounded timeouts.
 */
#define OSAL_WAIT_NONE                  (0u)
#define OSAL_WAIT_FOREVER               (0xFFFFFFFFu)

/**
 * @brief Conservative opaque static storage sizes (in 32-bit words, CD-01).
 *
 * WP1 Platform MUST verify with _Static_assert that FreeRTOS-MPU StaticTask_t,
 * StaticQueue_t, and StaticSemaphore_t fit within these word counts.
 */
#define OSAL_TASK_STORAGE_WORDS         (64u)
#define OSAL_QUEUE_STORAGE_WORDS        (32u)
#define OSAL_MUTEX_STORAGE_WORDS        (32u)
#define OSAL_SEM_STORAGE_WORDS          (32u)

/** @brief Task priorities from architecture v1.5 section 3 (safety_ctrl 6 > ... > service 2). */
#define OSAL_PRIO_IDLE                  (0u)
#define OSAL_PRIO_SERVICE               (2u)
#define OSAL_PRIO_ETH_NET               (3u)
#define OSAL_PRIO_MONITOR               (4u)
#define OSAL_PRIO_CAN_INV               (5u)
#define OSAL_PRIO_SAFETY_CTRL           (6u)

/** @brief OSAL status / error codes. */
typedef enum {
    OSAL_OK = 0u,
    OSAL_ERR_PARAM = 1u,
    OSAL_ERR_TIMEOUT = 2u,
    OSAL_ERR_FULL = 3u,
    OSAL_ERR_EMPTY = 4u,
    OSAL_ERR_ISR_FORBIDDEN = 5u,
    OSAL_ERR_INTERNAL = 6u
} osal_status_t;

/** @brief Task entry function prototype. */
typedef void (*osal_task_fn_t)(void *arg);

/** @brief Opaque static storage for a task control block (FreeRTOS StaticTask_t). */
typedef struct {
    uint32_t words[OSAL_TASK_STORAGE_WORDS];
} osal_task_storage_t;

/** @brief Opaque static storage for a queue control block (FreeRTOS StaticQueue_t). */
typedef struct {
    uint32_t words[OSAL_QUEUE_STORAGE_WORDS];
} osal_queue_storage_t;

/** @brief Opaque static storage for a mutex control block (FreeRTOS StaticSemaphore_t). */
typedef struct {
    uint32_t words[OSAL_MUTEX_STORAGE_WORDS];
} osal_mutex_storage_t;

/** @brief Opaque static storage for a binary semaphore control block. */
typedef struct {
    uint32_t words[OSAL_SEM_STORAGE_WORDS];
} osal_sem_storage_t;

/** @brief Opaque handle wrappers (non-null once created). */
typedef struct {
    void *impl;
} osal_task_handle_t;

typedef struct {
    void *impl;
} osal_queue_handle_t;

typedef struct {
    void *impl;
} osal_mutex_handle_t;

typedef struct {
    void *impl;
} osal_sem_handle_t;

/**
 * @brief Static task creation descriptor (architecture v1.5 section 3, 11.1).
 *
 * Caller provides stack buffer (in DTCM on target) and static TCB storage.
 * privileged must be false for all application tasks except where WP1
 * explicitly grants MPU privilege per architecture v1.5 section 11.1.
 */
typedef struct {
    const char          *name;
    osal_task_fn_t       entry;
    void                *arg;
    uint32_t            *stack_buf;
    osal_task_storage_t *storage;
    uint32_t             stack_words;
    uint32_t             priority;
    bool                 privileged;
} osal_task_cfg_t;

/**
 * @brief Create a statically allocated task.
 * @context Pre-scheduler init or privileged init task only. Never from ISR.
 */
osal_status_t osal_task_create_static(const osal_task_cfg_t *cfg,
                                      osal_task_handle_t *out_handle);

/**
 * @brief Return the handle of the currently executing task (KC-11).
 *
 * WP1 implements this with FreeRTOS xTaskGetCurrentTaskHandle().
 * Used by WP7 supervision_checkin_safety() to verify caller identity against
 * the bound owner_task handle.
 *
 * @return Handle of the calling task (impl == NULL if called before scheduler start).
 * @context Task context only. Non-blocking, O(1). Never from ISR.
 */
osal_task_handle_t osal_task_current(void);

/**
 * @brief Query whether the RTOS scheduler has started (KC-12a).
 *
 * WP1 implements this with (xTaskGetSchedulerState() != taskSCHEDULER_NOT_STARTED).
 * Used by WP7 supervision_register_safety_task() to seal safety check-in slots
 * read-only once pre-scheduler init finishes.
 *
 * @return false before scheduler start; true once scheduler has started.
 * @context Pre-scheduler init or task context. Non-blocking, O(1). Never from ISR.
 */
bool osal_scheduler_started(void);

/**
 * @brief Periodic delay until (*last_wake_ms + period_ms).
 * @context Task context only. Never from ISR.
 */
osal_status_t osal_delay_until_ms(uint32_t *last_wake_ms, uint32_t period_ms);

/**
 * @brief Return monotonic OS tick count in milliseconds (wraps at 2^32 ms).
 * @context Task or ISR context (non-blocking, O(1)).
 */
uint32_t osal_tick_ms(void);

/**
 * @brief Create a statically allocated queue.
 * @param storage      Caller-owned static queue control block.
 * @param item_buf     Caller-owned byte buffer of size (depth * item_size).
 * @param depth        Maximum number of queued items (> 0).
 * @param item_size    Size of each item in bytes (> 0).
 * @param out_handle   Receives initialized queue handle.
 * @context Pre-scheduler init or task context. Never from ISR.
 */
osal_status_t osal_queue_create_static(osal_queue_storage_t *storage,
                                       uint8_t *item_buf,
                                       uint32_t depth,
                                       uint32_t item_size,
                                       osal_queue_handle_t *out_handle);

/**
 * @brief Send one item to the back of a queue.
 * @note OSAL_WAIT_FOREVER is FORBIDDEN in safety_ctrl, can_inv, and monitor (KC-04).
 * @context Task context only. Never from ISR.
 */
osal_status_t osal_queue_send(osal_queue_handle_t q,
                              const void *item,
                              uint32_t timeout_ms);

/**
 * @brief Send one item to the back of a queue from an ISR (non-blocking).
 * @param higher_prio_woken Optional out flag; set true if context switch needed.
 * @context ISR context only (priority >= configMAX_SYSCALL_INTERRUPT_PRIORITY).
 */
osal_status_t osal_queue_send_from_isr(osal_queue_handle_t q,
                                       const void *item,
                                       bool *higher_prio_woken);

/**
 * @brief Receive one item from the front of a queue.
 * @note OSAL_WAIT_FOREVER is FORBIDDEN in safety_ctrl, can_inv, and monitor (KC-04).
 * @context Task context only. Never from ISR.
 */
osal_status_t osal_queue_recv(osal_queue_handle_t q,
                              void *out_item,
                              uint32_t timeout_ms);

/**
 * @brief Create a statically allocated mutex (priority inheritance enabled).
 * @context Pre-scheduler init or task context. Never from ISR.
 */
osal_status_t osal_mutex_create_static(osal_mutex_storage_t *storage,
                                       osal_mutex_handle_t *out_handle);

/**
 * @brief Acquire a mutex.
 * @note OSAL_WAIT_FOREVER is FORBIDDEN in safety_ctrl, can_inv, and monitor (KC-04).
 * @context Task context only. Never from ISR.
 */
osal_status_t osal_mutex_lock(osal_mutex_handle_t m, uint32_t timeout_ms);

/**
 * @brief Release a mutex previously acquired by the calling task.
 * @context Task context only. Never from ISR.
 */
osal_status_t osal_mutex_unlock(osal_mutex_handle_t m);

/**
 * @brief Create a statically allocated binary semaphore (initial state: empty).
 * @context Pre-scheduler init or task context. Never from ISR.
 */
osal_status_t osal_sem_create_static(osal_sem_storage_t *storage,
                                     osal_sem_handle_t *out_handle);

/**
 * @brief Take a binary semaphore.
 * @note OSAL_WAIT_FOREVER is FORBIDDEN in safety_ctrl, can_inv, and monitor (KC-04).
 * @context Task context only. Never from ISR.
 */
osal_status_t osal_sem_take(osal_sem_handle_t s, uint32_t timeout_ms);

/**
 * @brief Give a binary semaphore from task context.
 * @context Task context only. Never from ISR.
 */
osal_status_t osal_sem_give(osal_sem_handle_t s);

/**
 * @brief Give a binary semaphore from ISR context.
 * @param higher_prio_woken Optional out flag; set true if context switch needed.
 * @context ISR context only.
 */
osal_status_t osal_sem_give_from_isr(osal_sem_handle_t s,
                                     bool *higher_prio_woken);

#endif /* KDI1_OSAL_H */
