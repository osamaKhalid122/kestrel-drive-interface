#include "supervision_app.h"

#include <stddef.h>

static uint32_t            s_monitor_stack[SUPERVISION_MONITOR_STACK_WORDS];
static osal_task_storage_t s_monitor_tcb;

/*
 * DEV-705 (MISRA Rule 2.7 / 8.13): osal_task_fn_t requires void *arg.
 * DEV-706 (MISRA Rule 2.1 / 14.3): Standard infinite RTOS task loop on target.
 *
 * Waits one 100 ms period before the first supervision_step() so safety_ctrl (prio 6)
 * and can_inv (prio 5) complete a full 100 ms window before the first verdict lands
 * at t0 + 100 ms (~50 ms margin inside WP2's < 150 ms SAFE_OFF startup grace).
 */
void supervision_monitor_task(void *arg)
{
    uint32_t last_wake_ms = osal_tick_ms();

    (void)arg;
#if defined(SUPERVISION_TARGET_STM32H7)
    for (;;) {
        (void)osal_delay_until_ms(&last_wake_ms, SUPERVISION_MONITOR_PERIOD_MS);
        (void)supervision_step(last_wake_ms);
    }
#else
    (void)osal_delay_until_ms(&last_wake_ms, SUPERVISION_MONITOR_PERIOD_MS);
    (void)supervision_step(last_wake_ms);
#endif
}

osal_status_t supervision_start_task(osal_task_handle_t *out_handle)
{
    osal_task_cfg_t cfg;

    cfg.name = "monitor";
    cfg.entry = supervision_monitor_task;
    cfg.arg = NULL;
    cfg.priority = OSAL_PRIO_MONITOR;
    cfg.stack_words = SUPERVISION_MONITOR_STACK_WORDS;
    cfg.stack_buf = s_monitor_stack;
    cfg.storage = &s_monitor_tcb;
    cfg.privileged = false;

    return osal_task_create_static(&cfg, out_handle);
}
