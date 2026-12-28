#ifndef KDI1_SUPERVISION_APP_H
#define KDI1_SUPERVISION_APP_H

/**
 * @file supervision_app.h
 * @brief WP7 Supervision lifecycle, 100 ms evaluator, SVC handlers, freshness, and HAL hooks.
 *
 * Implements frozen Contracts v1.2 (ask-dsi6ja):
 *   - contracts/include/supervision_if.h
 *   - contracts/include/telemetry_if.h
 * Observes WP2 header (read-only; synced to WP2.2 SHA-256 a8323360... per WP7-05):
 *   - contracts/upstream/safety_ctrl.h
 *
 * Review closures: WP7-01..WP7-13, AC-W7-01..AC-W7-03, KC-19.
 */

#if defined(BUILD_PROFILE_RELEASE) && defined(KDI1_SUPERVISION_TEST_HOOKS)
#error "KDI1_SUPERVISION_TEST_HOOKS is forbidden in BUILD_PROFILE_RELEASE"
#endif
#include <stdbool.h>
#include <stdint.h>

#include "bsp_config.h"
#include "osal.h"
#include "supervision_if.h"
#include "telemetry_if.h"

/** @brief Monitor task stack depth in 32-bit words (provisional; bring-up >= 25% HWM margin). */
#define SUPERVISION_MONITOR_STACK_WORDS     (384u)

/** @brief Lock-free seqlock snapshot limits (matching WP1 .safety_snapshot / WP2 ED-27). */
#define SUPERVISION_SNAPSHOT_MAX_BYTES      (256u)
#define SUPERVISION_SNAPSHOT_MAX_RETRIES    (4u)

/** @brief Static ring buffer capacity for svc_log (entries, zero heap). */
#define SUPERVISION_LOG_CAPACITY            (32u)

/** @brief Bounded mutex timeout for svc_log (ms); OSAL_WAIT_FOREVER is forbidden (KC-04). */
#define SUPERVISION_LOG_MUTEX_TIMEOUT_MS    (5u)

/** @brief Target MPU linker section placement macros (WP7-03; no-op on host). */
#if defined(SUPERVISION_TARGET_STM32H7)
#define KDI1_SUPERVISION_PRIV_DATA __attribute__((section(".kdi1_supervision_priv")))
#define KDI1_SUPERVISION_MON_DATA  __attribute__((section(".monitor_data")))
#else
#define KDI1_SUPERVISION_PRIV_DATA
#define KDI1_SUPERVISION_MON_DATA
#endif

/**
 * @brief Reset-reason record matching WP1 authoritative bsp_reset_reason_t (AC-W7-02 / CI-703).
 *
 * Mirrors platform/include/bsp_reset_reason.h (RM0468 Rev 3 Sec 8.7.46, RCC_RSR 0x580244D0).
 */
typedef struct {
    uint32_t raw_rsr;
    bool     iwdg1;
    bool     wwdg1;
    bool     sft;
    bool     por;
    bool     bor;
    bool     pin;
    bool     lpwr;
    bool     cpu;
} supervision_reset_reason_t;

/** @brief Host-stubbable verdict queue publisher hook (matches re-frozen WP1 bsp_verdict_q_push). */
typedef struct {
    bool (*push_verdict)(const supervision_verdict_t *verdict);
} supervision_verdict_q_ops_t;

/** @brief Host-stubbable GPIO output hook for PE5 (LED_HEARTBEAT) and PE6 (LED_CAN_ACT). */
typedef struct {
    void (*set_led)(supervision_led_id_t led, bool on);
} supervision_led_ops_t;

/** @brief Host-stubbable BSP read hooks adapted to WP1 Phase 2 signatures (AC-W7-02 / CI-703). */
typedef struct {
    supervision_reset_reason_t (*get_reset_reason)(void);
    uint32_t (*get_ext_gpio_raw)(void);
    uint32_t (*get_uptime_ms)(void);
} supervision_bsp_ops_t;

/** @brief Read-only slot copy inside privileged supervision snapshot (WP7-F-01). */
typedef struct {
    uint32_t seq;
    uint32_t timestamp_ms;
    bool     valid;
} supervision_priv_slot_snap_t;

/** @brief Privileged-to-monitor read-only snapshot of .kdi1_supervision_priv (WP7-F-01). */
typedef struct {
    bool                         safety_binding_ok[3u];
    supervision_priv_slot_snap_t safety_slot[3u];
    supervision_priv_slot_snap_t qm_slot[2u];
    bool                         monitor_handle_ok;
    uint32_t                     spoof_count;
} supervision_priv_snapshot_t;

/** @brief Host-stubbable SVC gateway & ISR-check hooks for unprivileged tasks (WP7-03 / WP7-F-01). */
typedef struct {
    supervision_status_t (*checkin_safety_svc)(supervision_handle_t handle,
                                               uint32_t seq,
                                               uint32_t now_ms);
    supervision_status_t (*checkin_qm_svc)(supervision_qm_task_id_t task_id,
                                           uint32_t seq,
                                           uint32_t now_ms);
    bool (*in_isr)(void);
    bool (*read_priv_snapshot)(supervision_priv_snapshot_t *out);
} supervision_svc_ops_t;

/** @brief Gross SYSCLK-vs-LSI clock plausibility check hook (AC-W7-01; RM0468 capture UNVERIFIED). */
typedef struct {
    bool (*check_sysclk_vs_lsi)(void);
} supervision_clk_ops_t;

/** @brief WP7 initialization configuration (all pointers optional/NULL-safe). */
typedef struct {
    uint32_t                    qm_deadline_ms; /**< 0 selects SUPERVISION_QM_DEADLINE_MS (1000u). */
    supervision_verdict_q_ops_t verdict_q_ops;
    supervision_led_ops_t       led_ops;
    supervision_bsp_ops_t       bsp_ops;
    supervision_svc_ops_t       svc_ops;
    supervision_clk_ops_t       clk_ops;
} supervision_cfg_t;

/**
 * @brief Initialize WP7 supervision, LED, static-mutex logger, and telemetry modules.
 *
 * Refuses calls after osal_scheduler_started() or duplicate re-init with
 * SUPERVISION_ERR_UNAUTHORIZED (WP7-02).
 *
 * @context Privileged pre-scheduler init (WP1 app_init.c) ONLY.
 */
supervision_status_t supervision_init(const supervision_cfg_t *cfg, uint32_t now_ms);

/**
 * @brief Bind monitor's pre-scheduler supervision handle once (Lead ruling ask-uzr6vj).
 *
 * Rejects NULL/zero handle (SUPERVISION_ERR_PARAM), calls after osal_scheduler_started()
 * (SUPERVISION_ERR_UNAUTHORIZED), and duplicate binds (SUPERVISION_ERR_ALREADY_BOUND).
 *
 * @context Privileged pre-scheduler init (WP1 app_init.c) ONLY.
 */
supervision_status_t supervision_bind_monitor_handle(const supervision_handle_t *handle);

/**
 * @brief Privileged SVC handler for safety task check-in (WP7-03 / WP7-09).
 *
 * Dispatched by WP1 SVCall handler (or called directly in host unit tests).
 * Rejects ISR/handler-mode callers, invalid tokens, corrupted RAM_SM_3 bindings,
 * or mismatched caller task handles, saturating s_spoof_count inside privileged context.
 *
 * @context Privileged SVCall handler only (never called directly from unprivileged tasks).
 */
supervision_status_t supervision_svc_checkin_safety_handler(supervision_handle_t handle,
                                                            uint32_t seq,
                                                            uint32_t now_ms,
                                                            osal_task_handle_t caller,
                                                            bool in_isr);

/**
 * @brief Privileged SVC handler for QM task check-in (WP7-03).
 *
 * Dispatched by WP1 SVCall handler (or called directly in host unit tests).
 * Rejects ISR/handler-mode callers and invalid QM task IDs.
 *
 * @context Privileged SVCall handler only.
 */
supervision_status_t supervision_svc_checkin_qm_handler(supervision_qm_task_id_t task_id,
                                                        uint32_t seq,
                                                        uint32_t now_ms,
                                                        bool in_isr);

/**
 * @brief Privileged SVC handler exporting a read-only snapshot of .kdi1_supervision_priv (WP7-F-01).
 *
 * Keeps .kdi1_supervision_priv strictly privileged-RW / unprivileged-NO-ACCESS while
 * allowing the unprivileged monitor task (and spoof-count getter) to read state safely.
 *
 * @context Privileged SVCall handler only.
 */
bool supervision_svc_read_priv_snapshot_handler(supervision_priv_snapshot_t *out);

/** @brief Execute one 100 ms supervision evaluation cycle (non-blocking, O(1)). */
supervision_status_t supervision_step(uint32_t now_ms);

/** @brief Create the static unprivileged monitor task at OSAL_PRIO_MONITOR (prio 4, 384 words). */
osal_status_t supervision_start_task(osal_task_handle_t *out_handle);

/** @brief Monitor task entry point (waits 100 ms then runs supervision_step each period). */
void supervision_monitor_task(void *arg);

/**
 * @brief Evaluate canonical verdict freshness (WP7-04, KC-12b, matches WP2 watchdog_gate.c).
 *
 * Returns true iff verdict != NULL, verdict->pass_enc == SUPERVISION_PASS_ENC_TRUE,
 * verdict->failed_safety_mask == SUPERVISION_MASK_NONE, and
 * (uint32_t)(now_ms - verdict->timestamp_ms) <= SUPERVISION_VERDICT_MAX_AGE_MS (150u).
 */
bool supervision_verdict_is_fresh(const supervision_verdict_t *verdict, uint32_t now_ms);

/** @brief Read cumulative saturating count of rejected unauthorized/ISR check-ins (WP7-03). */
uint32_t supervision_get_spoof_count(void);

/** @brief Read cumulative count of verdict queue-full drops. */
uint32_t supervision_get_queue_drop_count(void);

/** @brief Read cumulative count of log writes dropped due to bounded mutex timeout. */
uint32_t supervision_get_log_drop_count(void);

/** @brief Convert WP1 bsp_reset_reason_t-compatible struct to TELEMETRY_RST_* bitmask (AC-W7-02). */
uint32_t supervision_reset_reason_to_mask(const supervision_reset_reason_t *rr);

/** @brief Advance LED pattern state machine by one 100 ms monitor tick. */
void svc_led_tick_100ms(void);

/** @brief Initialize LED service with optional GPIO hook. */
void svc_led_init(const supervision_led_ops_t *ops);

/** @brief Initialize static ring-buffer logger, static OSAL mutex, and log startup reset reason. */
void svc_log_init(uint32_t reset_reason_mask, uint32_t now_ms);

/** @brief Initialize telemetry aggregator with optional BSP read hooks. */
void svc_telemetry_init(const supervision_bsp_ops_t *ops);

#if defined(KDI1_SUPERVISION_TEST_HOOKS)
void supervision_test_reset_state(void);
void supervision_test_corrupt_sm3(uint32_t target);
void supervision_test_set_seqlock_gen(uint32_t gen);
void supervision_test_inject_seqlock_tear(uint32_t verdict_tears, uint32_t slot_tears);
void supervision_test_set_slot_gen(uint32_t slot, uint32_t gen);
void supervision_test_set_spoof_count(uint32_t count);
void svc_log_test_set_mutex_locked(bool locked);
uint32_t svc_log_test_append_str(char *dst, uint32_t dst_cap, uint32_t pos, const char *src);
#endif

#endif /* KDI1_SUPERVISION_APP_H */
