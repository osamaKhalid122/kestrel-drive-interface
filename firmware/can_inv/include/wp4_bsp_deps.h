/*
 * KDI-1 WP4 CAN: WP1 BSP dependency that WP4 calls but that is not yet in a
 * WP1-provided header copied into contracts/wp1/. Mirrors the exact prototype
 * ruled by the Lead for the WP1 delta.
 *
 * bsp_fdcan_shutdown(): privileged, idempotent WP1 SVC that clears the NVIC
 * enables for FDCAN1_IT0 and FDCAN1_IT1 (RM0468 Rev 3 interrupt table:
 * positions 19 and 21) and then RCC_APB1HENR.FDCANEN (RM0468 Rev 3 section
 * 8.7.45, offset 0x0EC, bit 8). WP4 never writes NVIC or RCC to shut FDCAN down.
 * Called by drv_fdcan on an FDCAN INIT handshake timeout, after TX gating and
 * the CCCR.INIT = 1 attempt.
 */
#ifndef KDI1_WP4_BSP_DEPS_H
#define KDI1_WP4_BSP_DEPS_H

void bsp_fdcan_shutdown(void);

#endif /* KDI1_WP4_BSP_DEPS_H */
