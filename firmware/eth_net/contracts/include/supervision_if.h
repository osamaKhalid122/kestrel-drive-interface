#ifndef KDI1_SUPERVISION_IF_H
#define KDI1_SUPERVISION_IF_H

/**
 * @file supervision_if.h
 * @brief Frozen task supervision, verdict, LED, and logging contract v1.2 (WP7).
 *
 * Ownership:
 *   - Implemented by: WP7 Supervision (monitor task, prio 4, 100 ms period).
 *   - Canonical verdict type (AC-W1-01): supervision_verdict_t defined here is the
 *     SINGLE canonical verdict type across WP1, WP2, and WP7. WP1's bsp_verdict_q.h
 *     queues supervision_verdict_t in MPU-aligned DTCM storage (depth 4); verdict
 *     queue storage is NOT defined in this header (Lead decision).
 *   - Consumed by: WP1 bsp_verdict_q, WP2 safety_ctrl, WP4 can_inv (safety check-in),
 *     WP5 eth_net and WP6 service (QM check-in and logging).
 *   - Freeze rule: changes require Firmware Lead approval.
 *
 * Architecture citations:
 *   - Architecture v1.5 section 3, 11.3, 13:
 *       * monitor runs at prio 4 (above QM eth_net=3 and service=2) every 100 ms.
 *       * Checks safety-related tasks (safety_ctrl, can_inv) against a 100 ms deadline.
 *       * Supervises QM tasks (eth_net, service) against a 1000 ms deadline
 *         (SUPERVISION_QM_DEADLINE_MS; AC-09) and reports degradation in status and
 *         logs ONLY; QM degradation NEVER changes the safety verdict and NEVER
 *         withholds the IWDG refresh.
 *       * Verdict encoding & consumer semantics (KC-06, AC-W1-01):
 *           - pass_enc uses SUPERVISION_PASS_ENC_TRUE (0xA5A55A5Au) and
 *             SUPERVISION_PASS_ENC_FALSE (0x3C3CC3C3u).
 *           - Consumer (safety_ctrl) MUST drain ALL queued items every cycle.
 *           - Any drained item with SUPERVISION_PASS_ENC_FALSE OR any non-canonical
 *             pass_enc value (anything other than SUPERVISION_PASS_ENC_TRUE) latches
 *             a fail.
 *           - Freshness rule (KC-12b, matches WP2 ED-04): a canonical PASS with
 *             timestamp ts_ms is fresh iff
 *               (uint32_t)(now_ms - ts_ms) <= SUPERVISION_VERDICT_MAX_AGE_MS
 *             using wrap-safe unsigned 32-bit subtraction; age > 150 ms is a fail.
 *       * monitor does NOT refresh the IWDG (WP2 safety_ctrl is sole refresher).
 *   - Caller isolation (KC-06 / KC-11 / KC-12a / CD-13):
 *       * Safety check-ins require a supervision_handle_t issued ONCE per safety
 *         task by privileged pre-scheduler init (supervision_register_safety_task()),
 *         bound to both the safety task ID and its osal_task_handle_t.
 *       * Once osal_scheduler_started() is true, all slots are sealed read-only;
 *         any post-scheduler or duplicate registration returns SUPERVISION_ERR_UNAUTHORIZED.
 *       * supervision_checkin_safety() queries osal_task_current() and rejects any
 *         caller whose handle does not match the bound owner_task.
 *   - Pinmap section 1: PE5 = LED_HEARTBEAT (active high), PE6 = LED_CAN_ACT (active high).
 */

#include <stdbool.h>
#include <stdint.h>

#include "osal.h"

/** @brief Monitor period, deadlines, and verdict staleness limits (arch v1.5 sec 3, 11.3; AC-09). */
#define SUPERVISION_MONITOR_PERIOD_MS       (100u)
#define SUPERVISION_SAFETY_DEADLINE_MS      (100u)
#define SUPERVISION_QM_DEADLINE_MS          (1000u)
#define SUPERVISION_VERDICT_MAX_AGE_MS      (150u)
#define SUPERVISION_VERDICT_QUEUE_DEPTH     (4u)

/**
 * @brief Canonical RAM_SM_3 verdict pass encoding (KC-06, AC-W1-01, arch v1.5 sec 11.6 TSR-18).
 *
 * CONSUMER RULE:
 *   1. Drain all queued supervision_verdict_t items every cycle.
 *   2. Any SUPERVISION_PASS_ENC_FALSE or non-canonical value (anything other than
 *      SUPERVISION_PASS_ENC_TRUE) is a FAIL.
 *   3. Wrap-safe freshness (KC-12b, WP2 ED-04): the latest canonical PASS is fresh
 *      iff (uint32_t)(now_ms - ts_ms) <= SUPERVISION_VERDICT_MAX_AGE_MS (150 ms);
 *      age > 150 ms is a FAIL.
 */
#define SUPERVISION_PASS_ENC_TRUE           (0xA5A55A5Au)
#define SUPERVISION_PASS_ENC_FALSE          (0x3C3CC3C3u)

/** @brief Bounded log message length (bytes, excluding NUL) for static ring buffer (CD-10). */
#define SUPERVISION_LOG_MAX_MSG_BYTES       (96u)

/** @brief Supervised task bitmask positions (plain uint32_t masks, no enum shifts). */
#define SUPERVISION_MASK_NONE               (0x00000000u)
#define SUPERVISION_MASK_SAFETY_CTRL        (0x00000001u)
#define SUPERVISION_MASK_CAN_INV            (0x00000002u)
#define SUPERVISION_MASK_MONITOR            (0x00000004u)
#define SUPERVISION_MASK_ETH_NET            (0x00000008u)
#define SUPERVISION_MASK_SERVICE            (0x00000010u)
#define SUPERVISION_MASK_ALL_SAFETY         (SUPERVISION_MASK_SAFETY_CTRL | SUPERVISION_MASK_CAN_INV | SUPERVISION_MASK_MONITOR)
#define SUPERVISION_MASK_ALL_QM             (SUPERVISION_MASK_ETH_NET | SUPERVISION_MASK_SERVICE)

/** @brief Status / error codes for supervision, LED, and logging APIs. */
typedef enum {
    SUPERVISION_OK = 0u,
    SUPERVISION_ERR_PARAM = 1u,
    SUPERVISION_ERR_INVALID_TASK = 2u,
    SUPERVISION_ERR_UNAUTHORIZED = 3u,
    SUPERVISION_ERR_ALREADY_BOUND = 4u,
    SUPERVISION_ERR_QUEUE_FULL = 5u,
    SUPERVISION_ERR_EMPTY = 6u
} supervision_status_t;

/** @brief Safety-related task identifiers (KC-06 / CD-13). */
typedef enum {
    SUPERVISION_SAFETY_TASK_SAFETY_CTRL = 0u, /**< prio 6; also observed via safety_ctrl_sequence() (ED-25). */
    SUPERVISION_SAFETY_TASK_CAN_INV = 1u,     /**< prio 5; 100 ms deadline. */
    SUPERVISION_SAFETY_TASK_MONITOR = 2u      /**< prio 4; monitor self-registration slot. */
} supervision_safety_task_id_t;

/** @brief QM task identifiers (KC-06 / CD-13; 1000 ms deadline, degradation only). */
typedef enum {
    SUPERVISION_QM_TASK_ETH_NET = 0u, /**< prio 3; degradation logged only, never affects IWDG. */
    SUPERVISION_QM_TASK_SERVICE = 1u  /**< prio 2; degradation logged only, never affects IWDG. */
} supervision_qm_task_id_t;

/**
 * @brief Opaque handle issued once per safety task before scheduler start (KC-06 / CD-13).
 *
 * Bound internally by WP7 to both the safety task ID and its osal_task_handle_t.
 * Zero-initialized handles are invalid and rejected by supervision_checkin_safety().
 */
typedef struct {
    uint32_t slot_token;
} supervision_handle_t;

/**
 * @brief Canonical monitor verdict record queued by WP1 bsp_verdict_q (depth 4; AC-W1-01).
 *
 * Consumer semantics (KC-12b, AC-W1-01): drain all items every cycle; any FAIL or
 * non-canonical pass_enc value counts as a fail; the latest canonical PASS is fresh
 * iff (uint32_t)(now_ms - timestamp_ms) <= SUPERVISION_VERDICT_MAX_AGE_MS (150 ms,
 * wrap-safe unsigned subtraction; age > 150 ms is a fail, matching WP2 ED-04).
 */
typedef struct {
    uint32_t sequence;            /**< Monotonic verdict counter. */
    uint32_t timestamp_ms;        /**< OS tick (ms) when verdict was evaluated. */
    uint32_t pass_enc;            /**< SUPERVISION_PASS_ENC_TRUE iff failed_safety_mask == 0u; else FALSE. */
    uint32_t failed_safety_mask;  /**< Subset of SUPERVISION_MASK_ALL_SAFETY that missed deadline. */
    uint32_t degraded_qm_mask;    /**< Subset of SUPERVISION_MASK_ALL_QM that missed 1000 ms deadline. */
} supervision_verdict_t;

/** @brief Status LED identifiers (pinmap.md section 1). */
typedef enum {
    SUPERVISION_LED_HEARTBEAT = 0u, /**< PE5, active high. */
    SUPERVISION_LED_CAN_ACT = 1u    /**< PE6, active high. */
} supervision_led_id_t;

/** @brief Status LED blink patterns driven by monitor task. */
typedef enum {
    SUPERVISION_LED_OFF = 0u,
    SUPERVISION_LED_ON = 1u,
    SUPERVISION_LED_SLOW_BLINK = 2u,  /**< e.g. 1 Hz nominal heartbeat. */
    SUPERVISION_LED_FAST_BLINK = 3u,  /**< e.g. 5 Hz fault / activity indication. */
    SUPERVISION_LED_PULSE = 4u        /**< Single short activity pulse (CAN RX/TX). */
} supervision_led_pattern_t;

/** @brief Log verbosity levels (architecture v1.5 section 15: "log level <n>"). */
typedef enum {
    SUPERVISION_LOG_ERROR = 0u,
    SUPERVISION_LOG_WARN = 1u,
    SUPERVISION_LOG_INFO = 2u,
    SUPERVISION_LOG_DEBUG = 3u
} supervision_log_level_t;

/**
 * @brief Fixed-size log entry stored in WP7's static ring buffer.
 *
 * NOTE (KC-10): Internal RAM structure only; NOT wire-serialized or packed for
 * external protocols. Field layout may contain natural compiler padding.
 */
typedef struct {
    uint32_t                timestamp_ms;
    supervision_log_level_t level;
    uint32_t                msg_len;
    char                    msg[SUPERVISION_LOG_MAX_MSG_BYTES + 1u];
} supervision_log_entry_t;

/**
 * @brief Bind a safety task to a one-time supervision handle (KC-06 / KC-12a / CD-13).
 *
 * Privileged pre-scheduler init ONLY. Issues one supervision_handle_t per
 * safety task ID, permanently binding it to owner_task. Once osal_scheduler_started()
 * returns true, all slots are sealed read-only; any call after scheduler start OR
 * for an already-bound slot returns SUPERVISION_ERR_UNAUTHORIZED.
 *
 * @param task_id    Safety task identifier.
 * @param owner_task Task handle returned by osal_task_create_static() for that task.
 * @param out_handle Receives the bound handle (non-null).
 * @return SUPERVISION_OK on success, SUPERVISION_ERR_UNAUTHORIZED if scheduler has
 *         started or slot is already bound, SUPERVISION_ERR_PARAM / _INVALID_TASK on bad args.
 * @context Privileged pre-scheduler init ONLY. Never from unprivileged tasks or ISR.
 */
supervision_status_t supervision_register_safety_task(supervision_safety_task_id_t task_id,
                                                      osal_task_handle_t owner_task,
                                                      supervision_handle_t *out_handle);

/**
 * @brief Record a liveness check-in from a registered safety task (KC-06 / CD-13).
 *
 * WP7 verifies that handle is valid AND that osal_task_current() matches the
 * owner_task bound during supervision_register_safety_task() (KC-11). Calls
 * from any other task (including any QM task) return SUPERVISION_ERR_UNAUTHORIZED.
 *
 * Note: WP2 safety_ctrl remains unchanged; WP7 observes safety_ctrl liveness via
 * safety_ctrl_sequence() (WP2 ED-25).
 *
 * @param handle Bound handle issued before scheduler start.
 * @param seq    Caller-maintained monotonic progress counter.
 * @param now_ms Current monotonic OS tick in milliseconds.
 * @context Bound safety task ONLY. Non-blocking, O(1). Never from ISR.
 */
supervision_status_t supervision_checkin_safety(supervision_handle_t handle,
                                                uint32_t seq,
                                                uint32_t now_ms);

/**
 * @brief Record a liveness check-in from a QM task (eth_net or service; KC-06 / CD-13).
 *
 * Accepts QM task IDs ONLY. QM liveness affects degraded_qm_mask and logs ONLY;
 * it NEVER alters pass_enc or withholds the IWDG refresh (arch v1.5 sec 11.3).
 *
 * @param task_id QM task identifier (SUPERVISION_QM_TASK_ETH_NET or _SERVICE).
 * @param seq     Caller-maintained monotonic progress counter.
 * @param now_ms  Current monotonic OS tick in milliseconds.
 * @context eth_net (prio 3) or service (prio 2) task. Non-blocking, O(1). Never from ISR.
 */
supervision_status_t supervision_checkin_qm(supervision_qm_task_id_t task_id,
                                            uint32_t seq,
                                            uint32_t now_ms);

/**
 * @brief Read the latest monitor verdict snapshot without blocking.
 * @param out_verdict Destination pointer (non-null).
 * @context Any unprivileged task context. Non-blocking, O(1).
 */
supervision_status_t supervision_get_latest_verdict(supervision_verdict_t *out_verdict);

/**
 * @brief Read current QM task degradation bitmask without blocking.
 * @return Bitmask of SUPERVISION_MASK_ETH_NET / SUPERVISION_MASK_SERVICE currently degraded.
 * @context Any unprivileged task context. Non-blocking, O(1).
 */
uint32_t supervision_get_qm_degradation(void);

/**
 * @brief Set the display pattern for a board status LED (PE5 or PE6).
 * @context monitor task (prio 4) or authorized status producers (can_inv for CAN_ACT pulse).
 *          Non-blocking, O(1). Never from ISR.
 */
supervision_status_t supervision_led_set_pattern(supervision_led_id_t led,
                                                 supervision_led_pattern_t pattern);

/**
 * @brief Append a bounded log message to the static ring buffer.
 *
 * Messages above the active verbosity level are dropped without error.
 * Secrets or unlock tokens MUST NEVER be passed to this function (CD-10).
 *
 * @param level   Message severity.
 * @param now_ms  Current monotonic OS tick in milliseconds.
 * @param msg     NUL-terminated ASCII message (truncated to SUPERVISION_LOG_MAX_MSG_BYTES).
 * @context Any unprivileged task context. Non-blocking, bounded O(N) copy. Never from ISR.
 */
supervision_status_t supervision_log_write(supervision_log_level_t level,
                                           uint32_t now_ms,
                                           const char *msg);

/**
 * @brief Set active log verbosity threshold (service-port "log level <n>").
 * @context service task (prio 2) or init. Non-blocking, O(1).
 */
supervision_status_t supervision_log_set_level(supervision_log_level_t level);

/**
 * @brief Get active log verbosity threshold.
 * @context Any unprivileged task context. Non-blocking, O(1).
 */
supervision_log_level_t supervision_log_get_level(void);

/**
 * @brief Pop the oldest unread log entry from the static ring buffer.
 * @param out_entry Destination entry pointer (non-null).
 * @return SUPERVISION_OK if an entry was read, SUPERVISION_ERR_EMPTY if none available.
 * @context service task (prio 2) only. Non-blocking, O(1).
 */
supervision_status_t supervision_log_read(supervision_log_entry_t *out_entry);

#endif /* KDI1_SUPERVISION_IF_H */
