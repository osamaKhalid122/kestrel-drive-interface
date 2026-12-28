/*
 * KDI-1 WP4 CAN: can_inv task entry (Phase A skeleton).
 * Architecture v1.5 section 3: priority 5, 768-word stack, 10 ms TX slot.
 * Bounded delay only, never OSAL_WAIT_FOREVER (contracts v1.2).
 * Kept in its own translation unit because the infinite loop is not host-testable;
 * excluded from host coverage like WP2 safety_ctrl_task.c, compiled in every build.
 */
#include "can_inv_core.h"

#include "osal.h"

_Static_assert(CAN_INV_TASK_PRIORITY == OSAL_PRIO_CAN_INV, "can_inv priority 5");
_Static_assert(CAN_INV_TASK_STACK_WORDS == 768u, "can_inv stack 768 words");

void can_inv_task(void *arg)
{
    uint32_t last_wake = osal_tick_ms();

    (void)arg;
    for (;;) {
        can_inv_cycle(osal_tick_ms());
        (void)osal_delay_until_ms(&last_wake, CAN_INV_TX_SLOT_MS);
    }
}

/* Interrupt entry points (RM0468 Rev 3 interrupt table: FDCAN1_IT0 position 19,
 * FDCAN1_IT1 position 21; architecture v1.5 section 4, priority 6). */
void FDCAN1_IT0_IRQHandler(void);
void FDCAN1_IT1_IRQHandler(void);

void FDCAN1_IT0_IRQHandler(void)
{
    can_inv_rx_isr();
}

void FDCAN1_IT1_IRQHandler(void)
{
    can_inv_err_isr();
}
