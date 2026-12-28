#include "safety_ctrl.h"
#include "safety_ctrl_internal.h"

#ifdef SAFETY_CTRL_USE_FREERTOS
#include "FreeRTOS.h"
#include "task.h"
#include <stddef.h>
#endif

/* ED-16: Thin RTOS task TU isolated from host coverage builds.
 * DEV-002 (MISRA Rule 2.7, Rule 8.13): FreeRTOS TaskFunction_t requires void *arg.
 * DEV-006 (MISRA Rule 2.1, Rule 14.3): Standard infinite RTOS task loop. */
void safety_ctrl_task(void *arg)
{
    (void)arg;
#ifdef SAFETY_CTRL_USE_FREERTOS
    TickType_t last_wake = xTaskGetTickCount();
    for (;;) {
        safety_ctrl_step();
        vTaskDelayUntil(&last_wake, pdMS_TO_TICKS(SAFETY_CTRL_TASK_PERIOD_MS));
    }
#else
    safety_ctrl_step();
#endif
}

#ifdef SAFETY_CTRL_USE_FREERTOS
bool safety_ctrl_start_task(void)
{
    static StaticTask_t s_task_tcb;
    static StackType_t  s_task_stack[SAFETY_CTRL_TASK_STACK_WORDS];
    TaskHandle_t handle = xTaskCreateStatic(safety_ctrl_task,
                                            "safety_ctrl",
                                            (uint32_t)SAFETY_CTRL_TASK_STACK_WORDS,
                                            NULL,
                                            (UBaseType_t)SAFETY_CTRL_TASK_PRIORITY,
                                            s_task_stack,
                                            &s_task_tcb);
    return (handle != NULL);
}
#endif
