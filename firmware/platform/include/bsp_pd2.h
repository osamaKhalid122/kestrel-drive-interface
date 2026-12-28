#ifndef KDI1_BSP_PD2_H
#define KDI1_BSP_PD2_H

#include <stdbool.h>
#include <stdint.h>

/*
 * KDI-1 WP1 Privileged PD2 (CAN_STB) BSRR Service Interface
 *
 * Citations:
 *   - pinmap.md Section 1 & Section 3.8: PD2 drives TCAN1044VDRQ1 STB (pin 83);
 *     R14 10 kOhm pull-up to +3V3; STB HIGH = standby, STB LOW = normal mode
 *     (TCAN1044-Q1 SLLSF17D Section 8.4.3).
 *   - Architecture v1.5 Section 11.2: PD2 and PD3 share privileged-only GPIOD
 *     (0x58020C00). WP1 owns a separate privileged PD2 BSRR-only service callable
 *     exclusively by the can_inv task (WP4). Never performs a read-modify-write
 *     on GPIOD->ODR (WP2-FR-01).
 *   - Lead ruling ask-jfvwka (WP1-02): bsp_pd2_is_standby() reads back PD2 state
 *     via privileged SVC BSP_SVC_ID_PD2_CAN_STB_GET. No unprivileged GPIOD mirror.
 *   - Contract: Strictly non-blocking (timeout = 0), O(1) bounded WCET.
 *     Unprivileged callers other than can_inv are rejected.
 */

/*
 * Set CAN transceiver standby state via atomic GPIOD->BSRR (true = standby/HIGH, false = normal/LOW).
 * Returns true if caller is authorized (can_inv) and BSRR write completed; false otherwise.
 * @context Unprivileged can_inv task context only (routes via SVC). Never from ISR.
 */
bool bsp_pd2_set_standby(bool standby);

/*
 * Read back current PD2 output state via privileged SVC BSP_SVC_ID_PD2_CAN_STB_GET.
 * Returns true = standby/HIGH (or safe fallback if unauthorized/error), false = normal/LOW.
 * @context Unprivileged can_inv task context only (routes via SVC). Never from ISR.
 */
bool bsp_pd2_is_standby(void);

#endif /* KDI1_BSP_PD2_H */
