#ifndef KDI1_CAN_INV_IF_H
#define KDI1_CAN_INV_IF_H

/**
 * @file can_inv_if.h
 * @brief Frozen supervisory CAN interface v1.1 for the 48 V motor inverter (WP4).
 *
 * Ownership:
 *   - Implemented by: WP4 CAN (can_inv task, prio 5, FDCAN1 driver + codec).
 *   - WP4 ALSO implements WP2's frozen inverter_if.h without modifying it.
 *   - WP4 consumes WP1's bsp_pd2.h (PD2 CAN_STB BSRR service) and bsp_svc.h
 *     (SVC gateways) and MUST NOT redefine PD2 or SVC interfaces (Lead decision).
 *   - PD2/CAN_STB ownership (KC-03): WP4 polls safety_ctrl_get_state() every
 *     can_inv cycle and drives PD2 low (normal mode) in SAFETY_STATE_LV_ENABLING,
 *     SAFETY_STATE_LV_ON, and SAFETY_STATE_SHUTDOWN, and high (standby) in
 *     SAFETY_STATE_SAFE_OFF, SAFETY_STATE_STANDBY_LV_OFF, and SAFETY_STATE_FAULT_OFF.
 *     WP2 safety_ctrl does NOT call into WP4 for PD2 control.
 *   - Consumed by: WP6 Service Port (status, stats, read-only EEPROM get, bus config,
 *     supervisory disable/clear), WP7 Supervision, telemetry aggregator.
 *   - Freeze rule: changes require Firmware Lead approval.
 *
 * Architecture citations:
 *   - Architecture v1.5 D5 & CD-04: KDI-1 is a supervisory node, NOT a motion
 *     controller. It sends ONLY Disable (0x019, cmd 0x00), Clear Faults (0x019,
 *     cmd 0xFF when Faulted), and read-only EEPROM get (0x01B -> 0x01D when
 *     ReadyToSwitch). Torque, velocity, and EEPROM writes are NOT offered in v1
 *     (can_inv_eeprom_set always returns CAN_INV_ERR_UNSUPPORTED).
 *   - Architecture v1.5 section 14: classic CAN default 500 kbit/s, 87.5% SP,
 *     80 MHz PLL2Q kernel clock, bus monitoring mode (CCCR.MON=1) while
 *     unconfigured, Tx FIFO only (ES0491 2.22.2).
 *   - Architecture v1.5 section 15 & INV-DOC-1 p.55: EEPROM get (0x01B) allowed
 *     only when the 48 V motor inverter is in ReadyToSwitch.
 *   - Architecture v1.5 D6: on stale upstream source, can_inv requests disable
 *     through safety_ctrl's normal request path.
 */

#include <stdbool.h>
#include <stdint.h>

/** @brief Default CAN bitrate and command repeat interval (architecture v1.5 sec 14, UNVERIFIED). */
#define CAN_INV_DEFAULT_BITRATE_BPS     (500000u)
#define CAN_INV_DEFAULT_CMD_PERIOD_MS   (100u)
#define CAN_INV_DEFAULT_TIMEOUT_MS      (1000u)

/**
 * @brief Upper bound on blocking wait for EEPROM get response (ms).
 *
 * Lead design choice (KC-04 / CD-14; not a vendor datasheet figure): bounds
 * service-task blocking wait and prevents unbounded waits. Values > 100 ms or 0
 * are rejected with CAN_INV_ERR_PARAM.
 */
#define CAN_INV_EEPROM_MAX_TIMEOUT_MS   (100u)

/** @brief Standard 11-bit CAN IDs used in v1 (inverter-interface-facts.md, INV-DOC-1; KC-08). */
#define CAN_INV_ID_STATE_RX             (0x016u)
#define CAN_INV_ID_CMD_TX               (0x019u)
#define CAN_INV_ID_EEPROM_GET_TX        (0x01Bu)
#define CAN_INV_ID_EEPROM_GET_RSP_RX    (0x01Du)

/** @brief Supervisory command bytes for 0x019 (D5: Disable and Clear Faults only). */
#define CAN_INV_CMD_DISABLE             (0x00u)
#define CAN_INV_CMD_CLEAR_FAULTS        (0xFFu)

/** @brief Error / status codes for WP4 supervisory CAN API. */
typedef enum {
    CAN_INV_OK = 0u,
    CAN_INV_ERR_PARAM = 1u,
    CAN_INV_ERR_NOT_CONFIGURED = 2u,
    CAN_INV_ERR_WRONG_STATE = 3u,
    CAN_INV_ERR_LV_NOT_OFF = 4u,
    CAN_INV_ERR_QUEUE_FULL = 5u,
    CAN_INV_ERR_BUS_OFF = 6u,
    CAN_INV_ERR_TIMEOUT = 7u,
    CAN_INV_ERR_UNSUPPORTED = 8u
} can_inv_status_t;

/** @brief Inverter state byte from 0x016 byte 0 (INV-DOC-1 Table 3, p.7). */
typedef enum {
    CAN_INV_STATE_INIT = 0u,
    CAN_INV_STATE_READY_TO_SWITCH = 1u,
    CAN_INV_STATE_ACTIVELY_SWITCHING = 2u,
    CAN_INV_STATE_FAULTED = 3u,
    CAN_INV_STATE_DISABLING = 5u,
    CAN_INV_STATE_FAULTING = 6u,
    CAN_INV_STATE_UNKNOWN = 0xFFu
} can_inv_state_t;

/** @brief Supported classic CAN bitrates (80 MHz PLL2Q, 16 tq; architecture v1.5 sec 14). */
typedef enum {
    CAN_INV_RATE_125K = 125000u,
    CAN_INV_RATE_250K = 250000u,
    CAN_INV_RATE_500K = 500000u,
    CAN_INV_RATE_1000K = 1000000u
} can_inv_bitrate_t;

/** @brief CAN bus configuration (persisted in WP1 bsp_flash_cfg_block_t; KC-08). */
typedef struct {
    can_inv_bitrate_t bitrate_bps;
    bool              fd_enable;
} can_inv_bus_cfg_t;

/**
 * @brief Read-only snapshot of inverter state, faults, and CAN bus statistics.
 *
 * Published via double-buffer / seqlock by can_inv task; readers never block.
 * Ordered widest-to-narrowest.
 */
typedef struct {
    uint32_t        sequence;              /**< Monotonic snapshot update counter. */
    uint32_t        last_rx_ms;            /**< OS tick (ms) of last valid 0x016 frame. */
    uint32_t        rx_age_ms;             /**< Age (ms) of last 0x016 at publish time. */
    uint32_t        rx_frame_count;        /**< Total valid RX frames decoded. */
    uint32_t        tx_frame_count;        /**< Total TX frames queued to FDCAN FIFO. */
    uint32_t        bus_off_count;         /**< Number of FDCAN bus-off entries. */
    uint32_t        bitrate_bps;           /**< Active nominal bitrate (bps). */
    can_inv_state_t inv_state;             /**< Decoded 0x016 byte 0 state. */
    uint16_t        fault_bits;            /**< Decoded 0x016 bytes 1..2 fault bitmask. */
    uint16_t        millis_since_last_cmd; /**< Decoded 0x016 bytes 6..7 (saturates 65535). */
    uint8_t         tx_err_count;          /**< FDCAN TEC. */
    uint8_t         rx_err_count;          /**< FDCAN REC. */
    bool            telemetry_present;     /**< True if fresh 0x016 received within window. */
    bool            configured;            /**< True if valid CRC config loaded (sec 14). */
    bool            bus_monitoring_mode;   /**< True while CCCR.MON=1 (bus-silent, sec 14). */
    bool            fd_enabled;            /**< False in v1 classic CAN default. */
    bool            transceiver_active;    /**< True when PD2 CAN_STB is driven low. */
} can_inv_snapshot_t;

/**
 * @brief Read latest inverter and CAN statistics snapshot without blocking.
 * @param out_snap Destination snapshot pointer (non-null).
 * @context Any unprivileged task context. Non-blocking, O(1).
 */
can_inv_status_t can_inv_get_snapshot(can_inv_snapshot_t *out_snap);

/**
 * @brief Request an immediate supervisory Disable command (0x019, data 0x00).
 * @context service task (prio 2) or safety_ctrl via inverter_if.h. Non-blocking.
 */
can_inv_status_t can_inv_request_disable(void);

/**
 * @brief Request Clear Faults command (0x019, data 0xFF).
 *
 * Rejected with CAN_INV_ERR_WRONG_STATE unless inverter is in CAN_INV_STATE_FAULTED
 * (INV-DOC-1 p.6-7, p.16).
 *
 * @context service task (prio 2) only. Non-blocking.
 */
can_inv_status_t can_inv_request_clear_faults(void);

/**
 * @brief Request an inverter EEPROM parameter read (0x01B -> 0x01D).
 *
 * Allowed only when inverter is in CAN_INV_STATE_READY_TO_SWITCH
 * (architecture v1.5 sec 15; INV-DOC-1 p.55).
 *
 * @param field_id    EEPROM field ID (byte 0 of 0x01B).
 * @param out_value   Receives little-endian int32 value on success.
 * @param timeout_ms  Bounded wait for 0x01D response: MUST satisfy
 *                    1 <= timeout_ms <= CAN_INV_EEPROM_MAX_TIMEOUT_MS (KC-04 / CD-14).
 *                    Values of 0 or > CAN_INV_EEPROM_MAX_TIMEOUT_MS return CAN_INV_ERR_PARAM.
 * @context service task (prio 2) only. Never from ISR or safety_ctrl.
 */
can_inv_status_t can_inv_eeprom_get(uint8_t field_id,
                                    int32_t *out_value,
                                    uint32_t timeout_ms);

/**
 * @brief Inverter EEPROM write placeholder (NOT offered in v1; CD-04 / KC-05).
 *
 * Retained in the header for API continuity; MUST always return
 * CAN_INV_ERR_UNSUPPORTED in v1 without transmitting any CAN frame.
 *
 * @param field_id    Unused in v1.
 * @param value       Unused in v1.
 * @param timeout_ms  Unused in v1.
 * @return Always CAN_INV_ERR_UNSUPPORTED in v1.
 * @context service task (prio 2) only. Never from ISR or safety_ctrl.
 */
can_inv_status_t can_inv_eeprom_set(uint8_t field_id,
                                    int32_t value,
                                    uint32_t timeout_ms);

/**
 * @brief Validate and apply a new CAN bus configuration (architecture v1.5 sec 14).
 *
 * Allowed ONLY while LV feed is off (lv_is_off == true; WP4 also cross-checks
 * safety_ctrl_get_state()). Caller (WP6) persists validated parameters into
 * WP1's CRC-protected flash config block.
 *
 * @param cfg       Desired bitrate (can_inv_bitrate_t) and classic/FD flag.
 * @param lv_is_off True only if safety_ctrl confirms LV feed is off.
 * @context service task (prio 2) only. Never from ISR.
 */
can_inv_status_t can_inv_set_bus_config(const can_inv_bus_cfg_t *cfg, bool lv_is_off);

#endif /* KDI1_CAN_INV_IF_H */
