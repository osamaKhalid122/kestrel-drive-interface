#ifndef KDI1_SERVICE_TASK_H
#define KDI1_SERVICE_TASK_H

/**
 * @file service_task.h
 * @brief WP6 service task (priority 2, 768-word stack, QM, unprivileged).
 *
 * Citations:
 *   - Architecture v1.5 section 3 task table: service, prio 2, 768 words, USB/UART RX.
 *   - osal.h: OSAL_PRIO_SERVICE = 2.
 *   - Architecture v1.5 section 11.3: service is QM; monitor reports degradation only.
 *   - Lead ruling 5: per-task MPU region over .usb_cdc_buf, service task only.
 */

#include "service_hooks_cfg.h"
#include <stdbool.h>
#include <stdint.h>

#include "osal.h"
#include "service_port_if.h"

/** @brief service task stack size in 32-bit words (architecture v1.5 section 3, estimate). */
#define SERVICE_TASK_STACK_WORDS        (768u)

/** @brief service task priority (architecture v1.5 section 3). */
#define SERVICE_TASK_PRIORITY           OSAL_PRIO_SERVICE

/** @brief Poll period of the service task in ms. UNVERIFIED: not fixed by architecture. */
#define SERVICE_TASK_PERIOD_MS          (10u)

/**
 * @brief Parameters of the per-task MPU region over .usb_cdc_buf (Lead ruling 5).
 *
 * osal_task_cfg_t (contracts v1.2) has no region field, so WP6 publishes the
 * parameters here and WP1 applies them to the service task only (AC-W1-02).
 * base must be aligned to size_bytes; size_bytes is a power of two.
 */
typedef struct {
    uintptr_t base;        /**< Address of the .usb_cdc_buf object. */
    uint32_t  size_bytes;  /**< Region size, power of two (2048, AC-W6-01 note: buffers 2x512 plus ring indices). */
    bool      read_write;  /**< True: unprivileged RW for the service task. */
    bool      execute_never; /**< True: XN. */
    uint8_t   tex;         /**< TEX field: 0b001 (AC-W6-01). */
    bool      cacheable;   /**< C bit: 0 (AC-W6-01). */
    bool      bufferable;  /**< B bit: 0 (AC-W6-01). */
    bool      shareable;   /**< S bit: 1 (AC-W6-01). */
} service_task_mpu_region_t;

/**
 * @brief Fill out with the service task's .usb_cdc_buf MPU region parameters.
 * @return true if out is non-null and base is aligned to the region size.
 * @context Privileged pre-scheduler init. Never from ISR.
 */
bool service_task_get_usb_mpu_region(service_task_mpu_region_t *out);

/**
 * @brief Single WP6 init entry point for WP1 app_init_run(): initialise the USB CDC
 *        and UART3 drivers, service_port_init(SERVICE_PORT_SESSION_TIMEOUT_MS),
 *        service_cmds_register_all(), then create the static unprivileged service task.
 *
 * Callable once only, privileged, before the scheduler starts. A second call, or a
 * call after osal_scheduler_started(), returns SERVICE_PORT_ERR_PARAM and changes
 * nothing. Any step failure is returned and the task is not created.
 * The unlock credential is loaded separately with service_port_set_config();
 * until then unlock is fail-closed.
 *
 * @context Privileged pre-scheduler init. Never from ISR.
 */
service_port_status_t service_init(void);

/**
 * @brief Create the static, unprivileged service task.
 * @context Pre-scheduler init (privileged init context). Never from ISR.
 */
osal_status_t service_task_start(void);

/**
 * @brief Task entry: polls both channels through service_port_poll() and checks in
 *        with supervision_checkin_qm(SUPERVISION_QM_TASK_SERVICE, ...).
 */
void service_task_entry(void *arg);

#if defined(KDI1_TEST_HOOKS)
/* Host-test only: completed service task cycles. */
uint32_t service_task_test_cycle_count(void);
void service_task_test_force_misaligned(bool force);
void service_test_reset_init(void);
#endif

/* Lead macro standard: test hooks must never be compiled into a RELEASE build. */
#if defined(KDI1_TEST_HOOKS) && defined(BUILD_PROFILE_RELEASE)
#error "KDI1_TEST_HOOKS must not be defined in a BUILD_PROFILE_RELEASE build"
#endif
#if defined(SERVICE_TEST_HOOKS) && defined(BUILD_PROFILE_RELEASE)
#error "SERVICE_TEST_HOOKS must not be defined in a BUILD_PROFILE_RELEASE build"
#endif
#if defined(SERVICE_HOST_BOUNDED_LOOP) && defined(BUILD_PROFILE_RELEASE)
#error "SERVICE_HOST_BOUNDED_LOOP must not be defined in a BUILD_PROFILE_RELEASE build"
#endif

#endif /* KDI1_SERVICE_TASK_H */
