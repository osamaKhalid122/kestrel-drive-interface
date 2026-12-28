#ifndef SAFETY_CTRL_H
#define SAFETY_CTRL_H

#include <stdbool.h>
#include <stdint.h>
#include "supervision_if.h"

/* ============================================================================
 * AC-04 / WP2-ED-24: IWDG debug freeze compile-time guard
 * DBGMCU_APB4FZ1 offset 0x054, bit 18 (IWDG1), reset 0x0000 0000
 * (RM0468 Rev 3 p.3233). Freeze is permitted in DEBUG builds ONLY.
 * ============================================================================ */
#ifndef PLATFORM_IWDG_DEBUG_FREEZE
#define PLATFORM_IWDG_DEBUG_FREEZE (0)
#endif
#if !defined(BUILD_PROFILE_DEBUG) && !defined(BUILD_PROFILE_RELEASE)
#error "Must define BUILD_PROFILE_DEBUG or BUILD_PROFILE_RELEASE"
#endif
#if defined(BUILD_PROFILE_DEBUG) && defined(BUILD_PROFILE_RELEASE)
#error "Cannot define both BUILD_PROFILE_DEBUG and BUILD_PROFILE_RELEASE"
#endif
#if (PLATFORM_IWDG_DEBUG_FREEZE != 0) && !defined(BUILD_PROFILE_DEBUG)
#error "PLATFORM_IWDG_DEBUG_FREEZE is forbidden in RELEASE builds"
#endif

/* Board revision selector: 0 = rev C (default), 1 = rev D diagnostics */
#ifndef SAFETY_CTRL_BOARD_REV_D
#define SAFETY_CTRL_BOARD_REV_D (0)
#endif

/* Task & queue static sizing (architecture.md v1.0 §3, §11; ED-05, ED-27) */
#define SAFETY_CTRL_TASK_PERIOD_MS      (1u)
#define SAFETY_CTRL_TASK_PRIORITY       (6u)
#define SAFETY_CTRL_TASK_STACK_WORDS    (512u)
#define SAFETY_CTRL_QUEUE_DEPTH         (8u)
#define SAFETY_CTRL_MON_QUEUE_DEPTH     SUPERVISION_VERDICT_QUEUE_DEPTH

/* ED-25: Seqlock reader retry bound on RO double-buffered snapshot.
 * If exhausted under extreme preemption, getter returns a defined safe fallback:
 * state = SAFETY_STATE_FAULT_OFF, fault_flags = SAFETY_FAULT_INTERNAL, lv_commanded = false. */
#define SAFETY_SNAPSHOT_MAX_RETRIES     (4u)

/* VBAT thresholds (mV) — architecture.md v1.5 §9, §10, §12, §23 D11; AC-05: median-of-3, no EMA */
#define SAFETY_VBAT_ENABLE_MIN_MV       (11500u)
#define SAFETY_VBAT_ENABLE_MAX_MV       (43000u)
#define SAFETY_VBAT_CUT_MIN_MV          (11000u)
#define SAFETY_VBAT_CUT_MAX_MV          (44000u) /* architecture v1.5 section 9 and D11; hardware lead OV analysis incl. TL431A drift: lowest trip 44.4 V */
#define SAFETY_VBAT_DEBOUNCE_SAMPLES    (3u)
#define SAFETY_VBAT_STALE_MS            (60u)

/* State-machine & supervision timings (ms) */
#define SAFETY_T_BOOT_MS                (5000u)
#define SAFETY_T_SHUTDOWN_MS            (2000u)
/* Rev D LV_OUT_SENSE plausibility ratio & timing constants (DEV-007; UNVERIFIED assumptions;
 * Hardware Lead rev D netlist 64929a6, sheet 1, R60 100k / R61 5.1k / C52 100 nF, gain 0.04853) */
#define SAFETY_T_LV_OFF_BLANK_MS        (500u)   /* UNVERIFIED — blanking after PD3 LOW */
#define SAFETY_T_LV_PLAUS_PERSIST_MS    (500u)   /* UNVERIFIED — persistence > 500 ms */
#define SAFETY_LV_PLAUS_MIN_VBAT_MV     (11000u) /* Evaluate ratio only while VBAT >= 11000 mV */
#define SAFETY_LV_PLAUS_ON_LV_MUL       (5u)     /* ON iff V_LV * 5 >= V_BAT * 4 */
#define SAFETY_LV_PLAUS_ON_VBAT_MUL     (4u)
#define SAFETY_LV_PLAUS_OFF_VBAT_MUL    (1u)     /* OFF iff V_LV * 5 <= V_BAT * 1 */
#define SAFETY_T_MONITOR_MAX_AGE_MS     SUPERVISION_VERDICT_MAX_AGE_MS /* ED-04 / AC-W1-01: verdict age > 150 ms = fail */
#define SAFETY_T_STARTUP_GRACE_MS       (150u)  /* ED-03/ED-28: grace strictly < 150 ms in SAFE_OFF only */
#define SAFETY_IWDG_REFRESH_PERIOD_MS   (50u)   /* ED-12/ED-22: 1 ms gate eval, 50 ms refresh decimation */
#define SAFETY_T_RUNTIME_SELFTEST_MS    (1000u) /* UNVERIFIED — Lead-accepted named constant (ED-09) */
#define SAFETY_GPIO_VERIFY_PERIOD_MS    (100u)  /* UNVERIFIED — Lead-accepted named constant (ED-11) */

/* ED-14 / ED-29: Source count and default masks as plain uint32_t constants (no enum bit-shifts) */
#define SAFETY_SRC_COUNT                (4u)
#define SAFETY_VALID_SRC_MASK           (0x0000000Fu)
#define SAFETY_ENABLE_SOURCES_MASK      (0x00000001u) /* SERVICE_PORT only */
#define SAFETY_CLEAR_FAULT_SOURCES_MASK (0x00000001u) /* SERVICE_PORT only */

/* Lead-accepted defaults */
#define SAFETY_REQUIRE_UNLOCK_DEFAULT       (true) /* WP2-FR-18 / architecture v1.5 D7: unlock required by default */
#define SAFETY_INV_FAULT_CUTS_FEED_DEFAULT  (true)

/* Fault bitmask (uint32_t) */
#define SAFETY_FAULT_NONE               (0x00000000u)
#define SAFETY_FAULT_SELFTEST           (0x00000001u)
#define SAFETY_FAULT_VBAT_UNDERVOLT     (0x00000002u)
#define SAFETY_FAULT_VBAT_OVERVOLT      (0x00000004u)
#define SAFETY_FAULT_VBAT_INVALID       (0x00000008u)
#define SAFETY_FAULT_OV_HW              (0x00000010u)
#define SAFETY_FAULT_LV_PLAUSIBILITY    (0x00000020u)
#define SAFETY_FAULT_TELEMETRY_TIMEOUT  (0x00000040u)
#define SAFETY_FAULT_INV_FAULT          (0x00000080u)
#define SAFETY_FAULT_SUPERVISION        (0x00000100u)
#define SAFETY_FAULT_INTERNAL           (0x00000200u)
#define SAFETY_FAULT_REVD_DIAG_UNAVAILABLE (0x00000400u) /* WP2-FR-19: REV_D diagnostics unavailable */
#define SAFETY_FAULT_LV_STUCK_ON           (0x00000800u) /* Rev D LV stuck-on after OFF blanking (reset-only) */

typedef enum {
    SAFETY_STATE_SAFE_OFF = 0u,
    SAFETY_STATE_STANDBY_LV_OFF = 1u,
    SAFETY_STATE_LV_ENABLING = 2u,
    SAFETY_STATE_LV_ON = 3u,
    SAFETY_STATE_SHUTDOWN = 4u,
    SAFETY_STATE_FAULT_OFF = 5u
} safety_state_t;

typedef enum {
    SAFETY_REQ_NONE = 0u,
    SAFETY_REQ_ENABLE = 1u,
    SAFETY_REQ_DISABLE = 2u,
    SAFETY_REQ_CLEAR_FAULT = 3u,
    SAFETY_REQ_UNLOCK = 4u,
    SAFETY_REQ_LOCK = 5u
} safety_request_t;

typedef enum {
    SAFETY_SRC_SERVICE_PORT = 0u,
    SAFETY_SRC_HOST_ETHERNET = 1u,
    SAFETY_SRC_INTERNAL = 2u,
    SAFETY_SRC_MONITOR = 3u
} safety_source_t;

typedef enum {
    SAFETY_REFUSE_NONE = 0u,
    SAFETY_REFUSE_DISALLOWED_SOURCE = 1u,
    SAFETY_REFUSE_LOCKED = 2u,
    SAFETY_REFUSE_FAULT_LATCHED = 3u,
    SAFETY_REFUSE_VBAT_INVALID = 4u,
    SAFETY_REFUSE_VBAT_OUT_OF_RANGE = 5u,
    SAFETY_REFUSE_WRONG_STATE = 6u,
    SAFETY_REFUSE_NON_CLEARABLE_FAULT = 7u,
    SAFETY_REFUSE_CAUSE_STILL_ACTIVE = 8u,
    SAFETY_REFUSE_MONITOR_NOT_READY = 9u,
    SAFETY_REFUSE_OV_ACTIVE = 10u,
    SAFETY_REFUSE_REVD_DIAG_UNAVAILABLE = 11u
} safety_refusal_t;

typedef enum {
    SAFETY_BIND_OK = 0u,
    SAFETY_BIND_ERR_INVALID_HANDLE = 1u,
    SAFETY_BIND_ERR_SCHEDULER_STARTED = 2u,
    SAFETY_BIND_ERR_ALREADY_BOUND = 3u
} safety_bind_status_t;

typedef struct {
    uint32_t allowed_sources_mask;
    bool     require_unlock;
    bool     inv_fault_cuts_feed;
} safety_ctrl_cfg_t;

/* ED-20: Ordered widest-to-narrowest to eliminate internal padding */
typedef struct {
    safety_state_t   state;
    uint32_t         fault_flags;
    safety_refusal_t last_refusal;
    uint32_t         vbat_mv;
    uint32_t         vbat_sample_seq;
    uint32_t         sequence;
    uint32_t         last_cycle_ms;
    uint32_t         last_monitor_report_ms;
    uint32_t         supervision_checkin_fail_count;
    bool             vbat_valid;
    bool             lv_commanded;
    bool             unlocked;
    bool             revd_available;
    bool             shutdown_timed_out;
    bool             monitor_has_reported;
    bool             monitor_pass;
    bool             in_startup_grace;
    bool             iwdg_refreshed_last_cycle;
} safety_status_t;

/* Public API (ED-19: safety_ctrl_step() is internal; ED-25: task check-in API removed) */
void                 safety_ctrl_init(const safety_ctrl_cfg_t *cfg);
safety_bind_status_t safety_ctrl_bind_supervision_handle(supervision_handle_t handle);
void            safety_ctrl_task(void *arg);
/* Queue push APIs — task-context only (Architecture Invariant AI-1, Lead ask-cuwjaa, arch v1.6):
 * safety_ctrl is the ONLY task at priority 6; only tasks at priority < 6 may push to the
 * request or monitor queues — NEVER call from an ISR, timer callback, or SVC handler.
 * Enforcement (osal_freertos_mpu.c rejecting a second prio >= 6 task + FreeRTOSConfig.h
 * static assert on timer task priority) is in progress in WP1. */
bool            safety_ctrl_request(safety_request_t req, safety_source_t src);          /* task-context only (AI-1) */
bool            safety_ctrl_clear_fault(safety_source_t src);                           /* task-context only (AI-1) */
bool            safety_ctrl_set_unlock(bool unlocked, safety_source_t src);             /* task-context only (AI-1) */
bool            safety_ctrl_monitor_verdict(const supervision_verdict_t *verdict);      /* task-context only (AI-1) */
safety_state_t  safety_ctrl_get_state(void);
uint32_t        safety_ctrl_sequence(void);
safety_status_t safety_ctrl_get_status(void);

#ifdef SAFETY_CTRL_USE_FREERTOS
bool            safety_ctrl_start_task(void);
#endif

#endif /* SAFETY_CTRL_H */
