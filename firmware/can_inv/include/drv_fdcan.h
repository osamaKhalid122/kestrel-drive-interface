/*
 * KDI-1 WP4 CAN: FDCAN1 driver.
 *
 * Citations:
 *   - RM0468 Rev 3 Table 8 (memory map): FDCAN1 0x4000 A000, CAN CCU 0x4000 A800,
 *     CAN message RAM 0x4000 AC00.
 *   - RM0468 Rev 3 section 61.4.1: software initialization (INIT, CCE), INIT read-back note.
 *   - RM0468 Rev 3 section 61.4.5 / 61.7.2: after reset the CCU does not provide a valid
 *     clock; calibration is bypassed with CCFG.BCC = 1 (bit 6); CDIV 0000 = divide by 1
 *     (61.4.6 "Clock calibration bypassed"). CCFG is writable only while FDCAN1
 *     CCCR.CCE and CCCR.INIT are set. CCFG reset value 0x0000 0004 has BCC = 0, while
 *     the BCC bit text says "1: Clock calibration unit bypassed (default configuration)".
 *     The discrepancy is UNVERIFIED; the driver sets BCC = 1 explicitly.
 *   - RM0468 Rev 3 section 61.5.6: CCCR reset 0x0000 0001; INIT bit 0, CCE bit 1, ASM bit 2,
 *     MON bit 5, FDOE bit 8. MON can only be set while CCE and INIT are set.
 *   - RM0468 Rev 3 section 61.5.7: NBTP.
 *   - RM0468 Rev 3 section 61.5.19 GFC, 61.5.20 SIDFC.
 *   - RM0468 Rev 3 sections 61.5.26-28 RXF0C/RXF0S/RXF0A, 61.5.34 TXBC, 61.5.35 TXFQS,
 *     61.5.38 TXBAR.
 *   - RM0468 Rev 3 section 61.5.12 ECR, 61.5.13 PSR (BO bit 7). Bus_Off recovery: the
 *     hardware sets INIT; once the CPU clears INIT the device waits for 129 bus idle
 *     sequences before resuming.
 *   - RM0468 Rev 3 sections 61.5.15 IR, 61.5.16 IE, 61.5.17 ILS, 61.5.18 ILE.
 *   - RM0468 Rev 3 sections 61.4.2, 61.4.18, 61.4.19: message RAM, element formats;
 *     standard ID stored in ID[28:18].
 *   - ES0491 Rev 9 section 2.22.2: use the Tx FIFO only (NDTB = 0, TFQM = 0).
 *   - pinmap.md section 1: PD0 FDCAN1_RX AF9, PD1 FDCAN1_TX AF9 (configured by WP1).
 *   - The driver never touches GPIOD; PD2 is owned by WP1 bsp_pd2.h.
 */
#ifndef KDI1_DRV_FDCAN_H
#define KDI1_DRV_FDCAN_H

#include <stdbool.h>
#include <stdint.h>

#include "can_inv_bit_timing.h"
#include "can_inv_codec.h"

#define DRV_FDCAN1_BASE_ADDR        (0x4000A000u)
#define DRV_FDCAN_CCU_BASE_ADDR     (0x4000A800u)
#define DRV_FDCAN_MSG_RAM_BASE_ADDR (0x4000AC00u)

#define DRV_FDCAN_CCCR_INIT_Msk     (0x00000001u) /* bit 0 */
#define DRV_FDCAN_CCCR_CCE_Msk      (0x00000002u) /* bit 1 */
#define DRV_FDCAN_CCCR_ASM_Msk      (0x00000004u) /* bit 2 */
#define DRV_FDCAN_CCCR_MON_Msk      (0x00000020u) /* bit 5 */
#define DRV_FDCAN_CCCR_FDOE_Msk     (0x00000100u) /* bit 8 */

typedef enum {
    DRV_FDCAN_OK = 0u,
    DRV_FDCAN_ERR_PARAM,
    DRV_FDCAN_ERR_TX_BLOCKED,
    DRV_FDCAN_ERR_FIFO_FULL,
    DRV_FDCAN_ERR_HW_TIMEOUT
} drv_fdcan_status_t;

/* Privileged, one-time, pre-scheduler FDCAN1 bring-up, called from WP1 app_init.c
 * (WP4-08): enables the FDCAN clock (RCC_APB1HENR.FDCANEN, bit 8), enables NVIC
 * FDCAN1_IT0/IT1 (positions 19 and 21), sets the CAN CCU bypass, the message RAM
 * layout and the full FDCAN1 configuration for classic CAN with the given timing.
 * monitoring = true keeps CCCR.MON = 1 (bus-silent). Returns
 * DRV_FDCAN_ERR_HW_TIMEOUT if INIT does not follow within the bounded poll count;
 * the INIT timeout fail-safe then latches. Never call from task context. */
drv_fdcan_status_t drv_fdcan_hw_init(const can_inv_bit_timing_t *timing, bool monitoring);

/* Runtime bit-timing reconfigure, called from the can_inv task (WP4-08). Touches
 * FDCAN1 registers only (CCCR INIT/CCE/MON, NBTP), never RCC, NVIC, the CCU or
 * message RAM. Same INIT handshake timeout behaviour and fail-safe latch as
 * drv_fdcan_hw_init(). Returns DRV_FDCAN_ERR_HW_TIMEOUT without touching the
 * peripheral while the fault is latched. */
drv_fdcan_status_t drv_fdcan_reconfigure(const can_inv_bit_timing_t *timing, bool monitoring);

/* Allow or block the TX path at the driver boundary (bus-silent / LV gating).
 * Ignored (TX stays blocked) while the INIT timeout fault is latched. */
void drv_fdcan_set_tx_allowed(bool allowed);

/* True after an FDCAN INIT handshake timeout in either direction. Latched until reset.
 * On the timeout the driver blocks TX, attempts CCCR.INIT = 1 and calls
 * bsp_fdcan_shutdown() (WP1). Later drv_fdcan_hw_init() and
 * drv_fdcan_reconfigure() calls return
 * DRV_FDCAN_ERR_HW_TIMEOUT without touching the peripheral. */
bool drv_fdcan_hw_faulted(void);

#if defined(CAN_INV_HOST_TEST) && defined(BUILD_PROFILE_RELEASE)
#error "CAN_INV_HOST_TEST hooks must not be compiled in a RELEASE build"
#endif
#if defined(CAN_INV_HOST_TEST)
/* Host unit-test hook only: models a reset. Not compiled on target. */
void drv_fdcan_test_reset_hw_fault(void);
#endif

/* Queue one frame to the Tx FIFO. Rejected unless TX is allowed, not monitoring,
 * not Bus_Off, and can_inv_codec_tx_allowed() accepts the frame. */
drv_fdcan_status_t drv_fdcan_send(const can_inv_frame_t *frame);

/* CCCR.MON readback. */
bool drv_fdcan_monitoring_mode(void);
uint32_t drv_fdcan_tx_count(void);
/* Number of 0x01A frames written to the Tx FIFO. Always 0: the guard rejects 0x01A. */
uint32_t drv_fdcan_tx_id_count(uint32_t id);

/* PSR.BO readback (RM0468 Rev 3 section 61.5.13). */
bool drv_fdcan_bus_off(void);
/* CCCR.INIT readback. */
bool drv_fdcan_init_mode(void);
/* Clear CCCR.INIT to start Bus_Off recovery (61.5.13 note). */
void drv_fdcan_start_bus_off_recovery(void);
/* ECR readback (61.5.12): TEC bits 7:0, REC bits 14:8. */
uint8_t drv_fdcan_tec(void);
uint8_t drv_fdcan_rec(void);

/* Pop one frame from Rx FIFO 0. Returns false when empty or out == NULL. */
bool drv_fdcan_rx_pop(can_inv_frame_t *out);

/* FDCAN1_IT0: drain Rx FIFO 0 into the can_inv RX queue (osal_queue_send_from_isr). */
void drv_fdcan_rx_isr_clear(void);
/* FDCAN1_IT1: clear the Bus_Off interrupt flag; the task polls PSR.BO. */
void drv_fdcan_err_isr(void);

#if defined(CAN_INV_HOST_TEST) && defined(BUILD_PROFILE_RELEASE)
#error "CAN_INV_HOST_TEST hooks must not be compiled in a RELEASE build"
#endif
#if defined(CAN_INV_HOST_TEST)
/* Host unit-test observation only. Counts calls of drv_fdcan_set_tx_allowed(true)
 * as requested by the caller, before the driver latch, and every drv_fdcan_send()
 * entry, including submits the driver blocks. Not compiled on target. */
void     drv_fdcan_test_reset_tx_observe(void);
uint32_t drv_fdcan_test_tx_allow_true_calls(void);
uint32_t drv_fdcan_test_send_calls(void);
#endif

#endif /* KDI1_DRV_FDCAN_H */
