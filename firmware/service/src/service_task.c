/**
 * @file service_task.c
 * @brief WP6 service task (static storage, unprivileged, QM check-in).
 */

/* Lead macro standard: host-test code must never be compiled into a RELEASE build. */
#if defined(KDI1_TEST_HOOKS) && defined(BUILD_PROFILE_RELEASE)
#error "KDI1_TEST_HOOKS must not be defined in a BUILD_PROFILE_RELEASE build"
#endif
#if defined(SERVICE_TEST_HOOKS) && defined(BUILD_PROFILE_RELEASE)
#error "SERVICE_TEST_HOOKS must not be defined in a BUILD_PROFILE_RELEASE build"
#endif
#if defined(SERVICE_HOST_BOUNDED_LOOP) && defined(BUILD_PROFILE_RELEASE)
#error "SERVICE_HOST_BOUNDED_LOOP must not be defined in a BUILD_PROFILE_RELEASE build"
#endif

#include "service_hooks_cfg.h"
#include "service_task.h"

#include <stddef.h>

#include "drv_uart.h"
#include "drv_usb_cdc.h"
#include "service_cmds.h"
#include "supervision_if.h"

static uint32_t            s_stack[SERVICE_TASK_STACK_WORDS];
static osal_task_storage_t s_tcb;
#if defined(KDI1_TEST_HOOKS)
static uint32_t            s_checkin_seq; /* shared with the test hook below */
#endif

#if defined(KDI1_TEST_HOOKS)
static bool s_force_misaligned;

void service_task_test_force_misaligned(bool force);
void service_task_test_force_misaligned(bool force)
{
    s_force_misaligned = force;
}
#endif

bool service_task_get_usb_mpu_region(service_task_mpu_region_t *out)
{
    bool ok = false;

    if (out != NULL) {
        const uint8_t *base = drv_usb_cdc_buf_base();

        out->base = (uintptr_t)base;
#if defined(KDI1_TEST_HOOKS)
        if (s_force_misaligned) {
            out->base += 1u; /* Host-test only: exercise the misalignment refusal. */
        }
#endif
        out->size_bytes = DRV_USB_CDC_MPU_REGION_BYTES;
        out->read_write = true;
        out->execute_never = true;
        /* AC-W6-01: Normal, Non-cacheable, Shareable = TEX 0b001, C=0, B=0, S=1.
         * Encoding per ARMv7-M Architecture Reference Manual (DDI0403) MPU RASR
         * memory attribute fields; see design note for the manual citation status. */
        out->tex = 0x1u;
        out->cacheable = false;
        out->bufferable = false;
        out->shareable = true;
        ok = ((out->base & (uintptr_t)(DRV_USB_CDC_MPU_REGION_BYTES - 1u)) == 0u);
    }
    return ok;
}

osal_status_t service_task_start(void)
{
    osal_task_handle_t handle;
    osal_task_cfg_t cfg;
    osal_status_t st;
    service_task_mpu_region_t region;

    /* Lead ruling 5: refuse to start if the USB buffer cannot be covered by
     * an aligned power-of-two per-task region. WP1 programs the region. */
    if (!service_task_get_usb_mpu_region(&region)) {
        st = OSAL_ERR_PARAM;
    } else {
        cfg.name = "service";
        cfg.entry = service_task_entry;
        cfg.arg = NULL;
        cfg.stack_buf = s_stack;
        cfg.storage = &s_tcb;
        cfg.stack_words = SERVICE_TASK_STACK_WORDS;
        cfg.priority = SERVICE_TASK_PRIORITY;
        cfg.privileged = false; /* service is QM and unprivileged (arch v1.5 section 11.1) */

        st = osal_task_create_static(&cfg, &handle);
    }
    return st;
}

void service_task_entry(void *arg)
{
    uint32_t last_wake = osal_tick_ms();

    (void)arg;
#if !defined(KDI1_TEST_HOOKS)
    static uint32_t s_checkin_seq; /* MISRA 8.9: used only here outside host tests */
#endif
    for (;;) {
        uint32_t now = osal_tick_ms();

        (void)service_port_poll(now);
        /* QM liveness check-in (contracts v1.2, KC-06 / CD-13). Deadline
         * SUPERVISION_QM_DEADLINE_MS = 1000 ms; degradation only. */
        s_checkin_seq++;
        (void)supervision_checkin_qm(SUPERVISION_QM_TASK_SERVICE, s_checkin_seq, now);
        (void)osal_delay_until_ms(&last_wake, SERVICE_TASK_PERIOD_MS);
#if defined(KDI1_TEST_HOOKS)
        break; /* Host unit test only: run exactly one cycle. */
#endif
    }
}

#if defined(KDI1_TEST_HOOKS)
uint32_t service_task_test_cycle_count(void);
uint32_t service_task_test_cycle_count(void)
{
    return s_checkin_seq;
}
#endif

#if defined(KDI1_TEST_HOOKS)
static bool s_service_init_done; /* shared with service_test_reset_init */
#endif

service_port_status_t service_init(void)
{
    service_port_status_t st = SERVICE_PORT_OK;
#if !defined(KDI1_TEST_HOOKS)
    static bool s_service_init_done; /* MISRA 8.9: used only here outside host tests */
#endif

    if (s_service_init_done || osal_scheduler_started()) {
        st = SERVICE_PORT_ERR_PARAM;
    } else {
        s_service_init_done = true;
        /* Host and target ring init always succeed (both return OK unconditionally). */
        (void)drv_usb_cdc_init();
        (void)drv_uart_init();
            /* Both calls succeed here: the timeout constant is non-zero and the
             * table was just emptied by service_port_init(). */
            (void)service_port_init(SERVICE_PORT_SESSION_TIMEOUT_MS);
            (void)service_cmds_register_all();
            if (service_task_start() != OSAL_OK) {
                st = SERVICE_PORT_ERR_IO;
            }
    }
    return st;
}

#if defined(KDI1_TEST_HOOKS)
void service_test_reset_init(void);
void service_test_reset_init(void)
{
    s_service_init_done = false;
}
#endif
