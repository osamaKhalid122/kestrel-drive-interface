#include "watchdog_gate.h"
#include <stddef.h>

void watchdog_gate_init(watchdog_gate_t *wg, uint32_t boot_ms)
{
    if (wg != NULL) {
        /* WP2-ED-22: Init last_refresh_ms = boot_ms so first refresh lands at boot_ms + 50 ms
         * (cleanly outside the ~25 ms IWDG_WINR closed window). */
        safety_sm3_write(&wg->boot_ms, boot_ms);
        safety_sm3_write(&wg->last_refresh_ms, boot_ms);
        safety_sm3_write(&wg->last_monitor_ms, boot_ms);
        safety_sm3_write_bool(&wg->monitor_reported, false);
        safety_sm3_write_bool(&wg->monitor_pass, false);
        safety_sm3_write_bool(&wg->monitor_fail_latched, false);
        safety_sm3_write_bool(&wg->grace_expired, false);
    }
}

void watchdog_gate_record_verdict(watchdog_gate_t *wg, const supervision_verdict_t *verdict)
{
    if ((wg != NULL) && (verdict != NULL)) {
        bool grace_exp = false;
        bool fail_latched = false;
        bool ok = true;

        safety_sm3_read_bool_acc(&wg->grace_expired, &grace_exp, &ok);
        safety_sm3_read_bool_acc(&wg->monitor_fail_latched, &fail_latched, &ok);

        if (ok) {
            /* AC-W1-01 / WP2-ED-27 / WP2-ED-28: Canonical PASS iff pass_enc == SUPERVISION_PASS_ENC_TRUE
             * and failed_safety_mask == 0u; any FAIL or non-canonical pass_enc latches fail. */
            const bool canonical_pass =
                (verdict->pass_enc == SUPERVISION_PASS_ENC_TRUE) &&
                (verdict->failed_safety_mask == SUPERVISION_MASK_NONE);

            if (!canonical_pass) {
                safety_sm3_write_bool(&wg->monitor_fail_latched, true);
                fail_latched = true;
            }
            if ((!grace_exp) && (!fail_latched)) {
                safety_sm3_write_bool(&wg->monitor_reported, true);
                safety_sm3_write_bool(&wg->monitor_pass, true);
                safety_sm3_write(&wg->last_monitor_ms, verdict->timestamp_ms);
            } else {
                safety_sm3_write_bool(&wg->monitor_pass, false);
            }
        }
    }
}

bool watchdog_gate_peek_monitor(watchdog_gate_t *wg,
                                uint32_t now_ms,
                                watchdog_monitor_status_t *out)
{
    bool ok = false;

    /* WP2-FR-07 & WP2-FR-10: NULL check on both wg and grouped out-struct */
    if ((wg != NULL) && (out != NULL)) {
        uint32_t boot = 0u;
        uint32_t last_mon = 0u;
        bool reported = false;
        bool pass = false;
        bool fail_latched = false;
        bool grace_exp = false;
        ok = true;

        safety_sm3_read_acc(&wg->boot_ms, &boot, &ok);
        safety_sm3_read_acc(&wg->last_monitor_ms, &last_mon, &ok);
        safety_sm3_read_bool_acc(&wg->monitor_reported, &reported, &ok);
        safety_sm3_read_bool_acc(&wg->monitor_pass, &pass, &ok);
        safety_sm3_read_bool_acc(&wg->monitor_fail_latched, &fail_latched, &ok);
        safety_sm3_read_bool_acc(&wg->grace_expired, &grace_exp, &ok);

        if (ok) {
            /* WP2-ED-28: Grace expiry (>= 150 ms without report) latches SUPERVISION permanently until reset */
            if ((!reported) && (!grace_exp)) {
                if ((uint32_t)(now_ms - boot) >= SAFETY_T_STARTUP_GRACE_MS) {
                    safety_sm3_write_bool(&wg->grace_expired, true);
                    grace_exp = true;
                }
            }

            out->reported = reported;
            out->last_ms = last_mon;
            out->grace_expired = grace_exp;

            if (grace_exp || fail_latched) {
                out->fresh_pass = false;
                out->supervision_fault = true;
            } else if (reported) {
                const bool fresh = pass && ((uint32_t)(now_ms - last_mon) <= SAFETY_T_MONITOR_MAX_AGE_MS);
                out->fresh_pass = fresh;
                out->supervision_fault = !fresh;
            } else {
                /* Still inside < 150 ms startup grace */
                out->fresh_pass = false;
                out->supervision_fault = false;
            }
        }
    }
    return ok;
}

void watchdog_gate_eval(const watchdog_gate_t *wg,
                        program_flow_t *pf,
                        uint32_t now_ms,
                        safety_state_t state,
                        bool pre_checks_ok,
                        watchdog_eval_t *out)
{
    /* WP2-ED-23: PF_STEP_WDG_EVAL is the final gated checkpoint (index 6 of 7) */
    program_flow_mark(pf, PF_STEP_WDG_EVAL);

    if ((wg != NULL) && (out != NULL)) {
        uint32_t boot = 0u;
        uint32_t last_ref = 0u;
        uint32_t last_mon = 0u;
        bool reported = false;
        bool pass = false;
        bool fail_latched = false;
        bool grace_exp = false;
        bool ok = true;

        out->gate_ok = false;
        out->allow_refresh = false;
        out->in_grace = false;
        out->monitor_has_reported = false;
        out->monitor_pass = false;
        out->ram_ok = false;
        out->last_monitor_report_ms = 0u;

        safety_sm3_read_acc(&wg->boot_ms, &boot, &ok);
        safety_sm3_read_acc(&wg->last_refresh_ms, &last_ref, &ok);
        safety_sm3_read_acc(&wg->last_monitor_ms, &last_mon, &ok);
        safety_sm3_read_bool_acc(&wg->monitor_reported, &reported, &ok);
        safety_sm3_read_bool_acc(&wg->monitor_pass, &pass, &ok);
        safety_sm3_read_bool_acc(&wg->monitor_fail_latched, &fail_latched, &ok);
        safety_sm3_read_bool_acc(&wg->grace_expired, &grace_exp, &ok);

        out->ram_ok = ok;
        if (ok) {
            out->monitor_has_reported = reported;
            out->monitor_pass = pass;
            out->last_monitor_report_ms = last_mon;

            if (pre_checks_ok && (!fail_latched) && (!grace_exp)) {
                if (reported) {
                    /* WP2-FR-09: Explicit defense-in-depth pass && age check */
                    const uint32_t age_ms = (uint32_t)(now_ms - last_mon);
                    out->gate_ok = pass && (age_ms <= SAFETY_T_MONITOR_MAX_AGE_MS);
                } else {
                    const uint32_t elapsed_ms = (uint32_t)(now_ms - boot);
                    if ((state == SAFETY_STATE_SAFE_OFF) &&
                        (elapsed_ms < SAFETY_T_STARTUP_GRACE_MS)) {
                        out->in_grace = true;
                        out->gate_ok = true;
                    }
                }
            }

            /* WP2-ED-22: Strictly >= 50 ms since last_refresh_ms (initialized to t0_ms) */
            if (out->gate_ok &&
                ((uint32_t)(now_ms - last_ref) >= SAFETY_IWDG_REFRESH_PERIOD_MS)) {
                out->allow_refresh = true;
            }
        }
    }
}

void watchdog_gate_mark_refreshed(watchdog_gate_t *wg, uint32_t now_ms)
{
    if (wg != NULL) {
        safety_sm3_write(&wg->last_refresh_ms, now_ms);
    }
}
