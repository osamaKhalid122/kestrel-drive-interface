#ifndef KDI1_BSP_SVC_H
#define KDI1_BSP_SVC_H

#include <stdbool.h>
#include <stdint.h>

/*
 * KDI-1 WP1 FreeRTOS-MPU Privileged SVC Gateway Interface
 *
 * Citations:
 *   - Architecture v1.5 Section 11.1 & 11.2: GPIOD (0x58020C00) and IWDG1 (0x58004800)
 *     are mapped privileged-only in MPU Region 7. Unprivileged tasks invoke hardware
 *     actions exclusively through WP1 SVC gateways that enforce caller task identity.
 *   - PM0253 Section 4.4 / Table 15: SVCall exception (vector 11).
 *   - Lead ruling ask-jfvwka (WP1-02, WP1-08): adds BSP_SVC_ID_PD2_CAN_STB_GET for
 *     privileged PD2 readback (no unprivileged GPIOD mirror), takes raw uint32_t id
 *     at the untrusted dispatcher boundary, and adds @context annotations.
 *
 * Caller Authorization Policy:
 *   - BSP_SVC_ID_LV_OUTPUT_SET   : safety_ctrl task ONLY (PD3 LV_EN atomic BSRR).
 *   - BSP_SVC_ID_IWDG_REFRESH    : safety_ctrl task ONLY (IWDG1_KR = 0xAAAA).
 *   - BSP_SVC_ID_PD2_CAN_STB     : can_inv task ONLY (PD2 CAN_STB atomic BSRR).
 *   - BSP_SVC_ID_PD2_CAN_STB_GET : can_inv task ONLY (PD2 ODR bit 2 privileged readback).
 */

typedef enum {
    BSP_SVC_ID_LV_OUTPUT_SET   = 0x10u, /* arg0: 0u = LV OFF, 1u = LV ON (safety_ctrl only) */
    BSP_SVC_ID_IWDG_REFRESH    = 0x11u, /* arg0: unused (safety_ctrl only) */
    BSP_SVC_ID_PD2_CAN_STB     = 0x12u, /* arg0: 0u = normal/LOW, 1u = standby/HIGH (can_inv only) */
    BSP_SVC_ID_PD2_CAN_STB_GET = 0x13u  /* arg0: unused; returns BSP_SVC_OK (LOW/normal) or BSP_SVC_OK_TRUE (HIGH/standby) */
} bsp_svc_id_t;

typedef enum {
    BSP_SVC_OK           = 0u, /* Success (or boolean false for GET services) */
    BSP_SVC_ERR_CALLER   = 1u, /* Calling task not authorized for requested service */
    BSP_SVC_ERR_BAD_ID   = 2u, /* Unknown SVC gateway ID */
    BSP_SVC_ERR_BAD_ARG  = 3u, /* Invalid argument value */
    BSP_SVC_OK_TRUE      = 4u  /* Success with boolean true result for GET services */
} bsp_svc_status_t;

/*
 * Invoke a WP1 privileged SVC gateway from unprivileged task context.
 * @context Unprivileged or privileged task context. Never from ISR. Non-blocking, O(1).
 */
bsp_svc_status_t bsp_svc_call(bsp_svc_id_t id, uint32_t arg0);

/*
 * Privileged dispatcher entry (called from SVCall handler in .privileged_functions).
 * Accepts raw untrusted uint32_t id popped from caller stack and validates bounds (WP1-08).
 * @context Privileged SVCall handler only (or host unit test). Never callable unprivileged.
 */
bsp_svc_status_t bsp_svc_dispatch(const void *caller_handle, uint32_t id, uint32_t arg0);

#endif /* KDI1_BSP_SVC_H */
