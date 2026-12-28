/*
 * KDI-1 WP1 Platform - Unprivileged Thumb-2 SVC Trap Stubs (Lead Ruling L-27)
 *
 * All 21 BSP SVC stubs live in unprivileged .text.bsp_svc_stubs (Flash R13,
 * RO+X for unprivileged tasks). Each stub invokes the hardware SVCall trap
 * with its compile-time immediate (#0xC0..#0xCA, #0xD0..#0xD9).
 *
 * ABI (L-27):
 *   Caller passes:  r0 = a0, r1 = a1, r2 = a2, r3 = uint32_t *out (or NULL)
 *   SVC_Handler / bsp_svc_trap_dispatch() writes:
 *     stacked_frame[0] = bsp_svc_status_t status -> restored into r0
 *     stacked_frame[1] = uint32_t out_val        -> restored into r1
 *     stacked_frame[2], stacked_frame[3]         -> preserved (r3 still holds out)
 *   On return from SVC: if (r3 != NULL) *r3 = r1; return r0.
 */
    .syntax unified
    .cpu cortex-m7
    .thumb

.macro BSP_SVC_STUB name, imm
    .section .text.bsp_svc_stubs, "ax", %progbits
    .align 2
    .global bsp_svc_trap_\name
    .type   bsp_svc_trap_\name, %function
    .thumb_func
bsp_svc_trap_\name:
    svc     #\imm
    cbz     r3, 1f
    str     r1, [r3]
1:
    bx      lr
    .size   bsp_svc_trap_\name, .-bsp_svc_trap_\name
.endm

/* Core & safety BSP SVC IDs (0xC0..0xC9) */
BSP_SVC_STUB lv_output_set,               0xC0
BSP_SVC_STUB iwdg_refresh,                0xC1
BSP_SVC_STUB pd2_can_stb,                 0xC2
BSP_SVC_STUB pd2_can_stb_get,             0xC3
BSP_SVC_STUB led_set,                     0xC4
BSP_SVC_STUB status_in_get,               0xC5
BSP_SVC_STUB reset_reason_get,            0xC6
BSP_SVC_STUB supervision_checkin_safety,  0xC7
BSP_SVC_STUB supervision_checkin_qm,      0xC8
BSP_SVC_STUB fdcan_shutdown,              0xC9
BSP_SVC_STUB lv_output_verify,            0xCA

/* Ethernet BSP SVC IDs (0xD0..0xD9) */
BSP_SVC_STUB eth_mdio_read,               0xD0
BSP_SVC_STUB eth_mdio_write,              0xD1
BSP_SVC_STUB eth_phy_rst_assert,          0xD2
BSP_SVC_STUB eth_phy_rst_release,         0xD3
BSP_SVC_STUB eth_phy_rst_is_rel,          0xD4
BSP_SVC_STUB eth_mac_read,                0xD5
BSP_SVC_STUB eth_mac_write,               0xD6
BSP_SVC_STUB eth_dma_desc_read,           0xD7
BSP_SVC_STUB eth_dma_desc_write,          0xD8
BSP_SVC_STUB eth_int_flag_take,           0xD9
