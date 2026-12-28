/*
 * KDI-1 WP4 CAN: WP4-internal public interface (init, task entry, cycle step, hooks).
 * Not part of the frozen contract pack; owned by WP4.
 *
 * Citations:
 *   - Architecture v1.5 section 3: can_inv task priority 5, stack 768 words, RX queue + 10 ms TX slot.
 *   - Contract osal.h: OSAL_PRIO_CAN_INV = 5.
 *   - WP2 inverter_if.h: WP4 implements the four inverter_if_* hooks.
 *   - Contracts v1.1 notice (Lead decisions): can_inv_set_lv_active is removed; can_inv polls
 *     safety_ctrl_get_state() every cycle and drives PD2/CAN_STB through bsp_pd2 from it.
 *     OSAL_WAIT_FOREVER is forbidden. CAN_INV_EEPROM_MAX_TIMEOUT_MS = 100u; a larger
 *     eeprom_get timeout returns CAN_INV_ERR_PARAM. No osal_critical.
 */
#ifndef KDI1_CAN_INV_CORE_H
#define KDI1_CAN_INV_CORE_H

#include <stdbool.h>
#include <stdint.h>

#include "bsp_config_block.h"
#include "can_inv_codec.h"
#include "supervision_if.h"

#define CAN_INV_TASK_PRIORITY       (5u)
#define CAN_INV_TASK_STACK_WORDS    (768u)
#define CAN_INV_TX_SLOT_MS          (10u)

/* Upper bound on can_inv_eeprom_get() timeout_ms: CAN_INV_EEPROM_MAX_TIMEOUT_MS (100u)
 * from contracts can_inv_if.h (KC-04 / CD-14). */

/* 0x01A EEPROM Set Parameter, received by the inverter ([INV-DOC-1] p.41). Never
 * transmitted in v1 (CD-04). Defined locally because contracts v1.1 drops the
 * EEPROM_SET ID macros. */
#define CAN_INV_ID_EEPROM_SET_LOCAL (0x01Au)

/* Upstream staleness limit (architecture v1.5 section 12, D6). Uses the contract
 * default timeout of 1000 ms; the upstream timeout is UNVERIFIED against system needs. */
#define CAN_INV_UPSTREAM_STALE_MS   (CAN_INV_DEFAULT_TIMEOUT_MS)

/* Telemetry freshness window for 0x016. UNVERIFIED: inverter telemetry periods are
 * not published (inverter-interface-facts.md section 1). Set to the contract default
 * timeout of 1000 ms. */
#define CAN_INV_TELEMETRY_FRESH_MS  (CAN_INV_DEFAULT_TIMEOUT_MS)

/*
 * Bind the supervision handle issued by privileged pre-scheduler init through
 * supervision_register_safety_task(SUPERVISION_SAFETY_TASK_CAN_INV, ...) (KC-06 / CD-13).
 * Until bound, can_inv checks in nowhere and counts a check-in failure each cycle.
 * Context: pre-scheduler init.
 */
/* Result of can_inv_bind_supervision_handle() (Lead ruling: distinct error per rejection). */
typedef enum {
    CAN_INV_BIND_OK = 0,
    CAN_INV_BIND_ERR_NULL,
    CAN_INV_BIND_ERR_INVALID,
    CAN_INV_BIND_ERR_SCHEDULER_STARTED,
    CAN_INV_BIND_ERR_ALREADY_BOUND
} can_inv_bind_status_t;

/* Binds once, only before the scheduler starts. A zero slot_token is an invalid handle
 * (supervision_if.h). Caller: WP1 platform/src/app_init.c (privileged, pre-scheduler). */
can_inv_bind_status_t can_inv_bind_supervision_handle(const supervision_handle_t *handle);

/* FDCAN1_IT0 handler body: moves Rx FIFO 0 frames into the static RX queue. */
void can_inv_rx_isr(void);
/* FDCAN1_IT1 handler body: clears the Bus_Off interrupt flag. */
void can_inv_err_isr(void);
/* Frames dropped because the RX queue was full (test observation). */
uint32_t can_inv_rx_queue_drops(void);
/* True while the upstream source is stale (test observation). */
bool can_inv_upstream_stale(void);

#if defined(CAN_INV_HOST_TEST) && defined(BUILD_PROFILE_RELEASE)
#error "CAN_INV_HOST_TEST hooks must not be compiled in a RELEASE build"
#endif
#if defined(CAN_INV_HOST_TEST)
/* Host unit-test hook only: forgets the bound handle. Not compiled on target. */
void can_inv_test_unbind_supervision(void);
/* Host unit-test hooks only. disturb 1: generation changes across the copy;
 * disturb 2: generation odd during the copy. Not compiled on target. */
void can_inv_test_seqlock_disturb(uint32_t mode);
void can_inv_test_seqlock_tear_left(uint32_t n);
uint32_t can_inv_test_seqlock_tries(void);
void can_inv_test_seqlock_tries_clear(void);
void can_inv_test_set_cfg_bitrate(uint32_t bitrate);
/* Host unit-test hook only: models a reset of the latched INIT timeout fault. */
void can_inv_test_reset_hw_fault(void);
#endif

/* Number of cycles whose safety check-in was not accepted (test observation). */
uint32_t can_inv_supervision_checkin_failures(void);

/*
 * Latched FDCAN INIT handshake timeout (Lead bring-up condition, WP4-10, DEV-410).
 * If drv_fdcan_hw_init() (pre-scheduler) or drv_fdcan_reconfigure() (can_inv task,
 * bus-config re-init) reports DRV_FDCAN_ERR_HW_TIMEOUT in either direction, can_inv
 * latches a hardware fault until reset:
 *   - the driver blocks TX, attempts CCCR.INIT = 1 and calls the WP1 hook
 *     bsp_fdcan_shutdown();
 *   - can_inv calls safety_ctrl_request(SAFETY_REQ_DISABLE, SAFETY_SRC_INTERNAL)
 *     exactly once and stops supervision check-ins permanently, so the monitor sees
 *     a missed deadline;
 *   - can_inv_init() and every contract API (can_inv_get_snapshot,
 *     can_inv_request_disable, can_inv_request_clear_faults, can_inv_eeprom_get,
 *     can_inv_eeprom_set, can_inv_set_bus_config) return CAN_INV_ERR_NOT_CONFIGURED,
 *     meaning the node is never usable. Contract v1.2 is frozen and has no
 *     hardware-fault code; KC-21 (v1.3) adds CAN_INV_ERR_HW_FAULT and KC-22 (v1.3)
 *     adds a snapshot hw_fault field. Until then get_snapshot refuses too.
 */

/*
 * Initialise can_inv from the flash config block read by WP1/integration.
 * cfg == NULL, or cfg_crc_valid == false, or bad magic/version/bitrate, or fd flag set
 * => "not configured": bus monitoring mode, no TX (architecture v1.5 section 14).
 * Starts with LV inactive (PD2 standby).
 * Calls the privileged drv_fdcan_hw_init(); returns CAN_INV_ERR_NOT_CONFIGURED if
 * that reports an INIT timeout or a hardware fault is already latched (DEV-410).
 * Called exactly once from WP1 app_init_run, privileged, pre-scheduler.
 * Its failure does not block the scheduler: the CAN fault stays latched and
 * Disable is requested. Not re-entrant.
 */
can_inv_status_t can_inv_init(const bsp_flash_cfg_block_t *cfg, bool cfg_crc_valid);

/* can_inv task entry (osal_task_fn_t). Phase A skeleton: runs cycles on the 10 ms slot. */
void can_inv_task(void *arg);

/* One can_inv cycle: poll LV state (KC-03), apply bus-silent policy and PD2, check in. */
void can_inv_cycle(uint32_t now_ms);

/* Feed one received frame (Phase A test/RX path; Phase B drains the ISR queue). */
void can_inv_on_rx(const can_inv_frame_t *frame, uint32_t now_ms);

/* Record an upstream command-source refresh (D6). Phase B wires the source. */
void can_inv_note_upstream_activity(uint32_t now_ms);

/* Liveness sequence counter observed by tests (architecture v1.5 section 11.3). */
uint32_t can_inv_sequence(void);

/* Number of frames accepted by the driver TX path since init (test observation). */
uint32_t can_inv_tx_queued_count(void);

/* Number of 0x01A frames accepted by the driver TX path since init. Must stay 0 (CD-04). */
uint32_t can_inv_tx_eeprom_set_count(void);

/* Effective LV-active value after KC-03 arbitration (test observation). */
bool can_inv_lv_active_effective(void);

#endif /* KDI1_CAN_INV_CORE_H */
