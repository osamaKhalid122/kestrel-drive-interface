#ifndef KDI1_TELEMETRY_IF_H
#define KDI1_TELEMETRY_IF_H

/**
 * @file telemetry_if.h
 * @brief Frozen unified read-only system status snapshot contract v1.1.
 *
 * Ownership:
 *   - Implemented by: WP7 Supervision (aggregates read-only snapshots from
 *     WP1 reset reason, WP2 safety_ctrl_get_status(), WP3 vbat_telemetry_get(),
 *     WP4 can_inv_get_snapshot(), WP5 eth_if_get_snapshot(), WP6 session status,
 *     and WP7 supervision_get_latest_verdict()).
 *   - Consumed by: WP6 Service Port ("status" and "info" commands; arch v1.5 sec 15),
 *     future WP5 Ethernet telemetry publisher (when inverter protocol is defined).
 *   - Freeze rule: changes require Firmware Lead approval.
 *
 * Rules:
 *   - Read-only aggregation; never modifies safety state and never blocks writers
 *     (architecture v1.5 section 3).
 *   - Uses stdint/stdbool and frozen contract headers only.
 */

#include <stdbool.h>
#include <stdint.h>

#include "can_inv_if.h"
#include "eth_if.h"
#include "service_port_if.h"
#include "supervision_if.h"
#include "vbat_telemetry_if.h"

/** @brief Status codes for telemetry snapshot retrieval. */
typedef enum {
    TELEMETRY_OK = 0u,
    TELEMETRY_ERR_PARAM = 1u
} telemetry_status_t;

/** @brief Reset-reason bitmask reported by WP1 bsp_reset_reason_get() (arch v1.5 sec 5, 13). */
#define TELEMETRY_RST_NONE              (0x00000000u)
#define TELEMETRY_RST_POR               (0x00000001u)
#define TELEMETRY_RST_PIN               (0x00000002u)
#define TELEMETRY_RST_SW                (0x00000004u)
#define TELEMETRY_RST_IWDG              (0x00000008u)
#define TELEMETRY_RST_WWDG              (0x00000010u)
#define TELEMETRY_RST_BOR               (0x00000020u)

/**
 * @brief Mirrored safety_state_t values (CD-11, KC-10).
 *
 * Verified in lockstep with WP2 safety_ctrl.h via _Static_assert whenever
 * safety_ctrl.h is included alongside this header under C11.
 */
#define TELEMETRY_SAFETY_STATE_SAFE_OFF        (0u)
#define TELEMETRY_SAFETY_STATE_STANDBY_LV_OFF  (1u)
#define TELEMETRY_SAFETY_STATE_LV_ENABLING     (2u)
#define TELEMETRY_SAFETY_STATE_LV_ON           (3u)
#define TELEMETRY_SAFETY_STATE_SHUTDOWN        (4u)
#define TELEMETRY_SAFETY_STATE_FAULT_OFF       (5u)

#if defined(SAFETY_CTRL_H) && defined(__STDC_VERSION__) && (__STDC_VERSION__ >= 201112L)
_Static_assert((uint32_t)SAFETY_STATE_SAFE_OFF == TELEMETRY_SAFETY_STATE_SAFE_OFF,
               "telemetry_safety_summary_t SAFE_OFF out of step with safety_ctrl.h");
_Static_assert((uint32_t)SAFETY_STATE_STANDBY_LV_OFF == TELEMETRY_SAFETY_STATE_STANDBY_LV_OFF,
               "telemetry_safety_summary_t STANDBY_LV_OFF out of step with safety_ctrl.h");
_Static_assert((uint32_t)SAFETY_STATE_LV_ENABLING == TELEMETRY_SAFETY_STATE_LV_ENABLING,
               "telemetry_safety_summary_t LV_ENABLING out of step with safety_ctrl.h");
_Static_assert((uint32_t)SAFETY_STATE_LV_ON == TELEMETRY_SAFETY_STATE_LV_ON,
               "telemetry_safety_summary_t LV_ON out of step with safety_ctrl.h");
_Static_assert((uint32_t)SAFETY_STATE_SHUTDOWN == TELEMETRY_SAFETY_STATE_SHUTDOWN,
               "telemetry_safety_summary_t SHUTDOWN out of step with safety_ctrl.h");
_Static_assert((uint32_t)SAFETY_STATE_FAULT_OFF == TELEMETRY_SAFETY_STATE_FAULT_OFF,
               "telemetry_safety_summary_t FAULT_OFF out of step with safety_ctrl.h");
#endif

/**
 * @brief Safety controller summary fields mirrored from WP2 safety_status_t
 *        so consumers need not include WP2 internals if undesired (CD-11).
 */
typedef struct {
    uint32_t state;             /**< Matches safety_state_t / TELEMETRY_SAFETY_STATE_* (0..5). */
    uint32_t fault_flags;       /**< Matches SAFETY_FAULT_* bitmask. */
    uint32_t last_refusal;      /**< Matches safety_refusal_t numeric value. */
    uint32_t sequence;          /**< Monotonic safety_ctrl cycle counter. */
    bool     lv_commanded;      /**< True when PD3 LV_EN is commanded high. */
    bool     unlocked;          /**< True when unlock gate is satisfied. */
    bool     revd_available;    /**< True when rev D diagnostics are active. */
} telemetry_safety_summary_t;

/** @brief Unified read-only KDI-1 status snapshot. */
typedef struct {
    uint32_t                   uptime_ms;
    uint32_t                   reset_reason_mask;
    uint32_t                   ext_gpio_raw_mask; /**< Bits 0..2 = PE2..PE4 raw inputs (sec 22.0 A1). */
    telemetry_safety_summary_t safety;
    vbat_telemetry_snapshot_t  vbat;
    can_inv_snapshot_t         can_inv;
    eth_snapshot_t             eth;
    supervision_verdict_t      verdict;
    service_session_status_t   service_session;
} telemetry_snapshot_t;

/**
 * @brief Collect a consistent read-only system status snapshot without blocking.
 * @param out_snap Destination snapshot pointer (non-null).
 * @context service task (prio 2) or monitor task (prio 4). Non-blocking, O(1).
 *          Never from ISR.
 */
telemetry_status_t telemetry_if_get_snapshot(telemetry_snapshot_t *out_snap);

#endif /* KDI1_TELEMETRY_IF_H */
