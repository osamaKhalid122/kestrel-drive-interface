#ifndef WATCHDOG_GATE_H
#define WATCHDOG_GATE_H

#include <stdbool.h>
#include <stdint.h>
#include "safety_ctrl.h"
#include "safety_ram_sm3.h"
#include "program_flow.h"

typedef struct {
    safety_sm3_u32_t boot_ms;
    safety_sm3_u32_t last_refresh_ms;
    safety_sm3_u32_t last_monitor_ms;
    safety_sm3_u32_t monitor_reported;
    safety_sm3_u32_t monitor_pass;
    safety_sm3_u32_t monitor_fail_latched;
    safety_sm3_u32_t grace_expired;
} watchdog_gate_t;

/* WP2-FR-10: Grouped out-parameter struct eliminates adjacent bool* parameters */
typedef struct {
    uint32_t last_ms;
    bool     reported;
    bool     fresh_pass;
    bool     supervision_fault;
    bool     grace_expired;
} watchdog_monitor_status_t;

typedef struct {
    uint32_t last_monitor_report_ms;
    bool     gate_ok;
    bool     allow_refresh;
    bool     in_grace;
    bool     monitor_has_reported;
    bool     monitor_pass;
    bool     ram_ok;
} watchdog_eval_t;

void watchdog_gate_init(watchdog_gate_t *wg, uint32_t boot_ms);
void watchdog_gate_record_verdict(watchdog_gate_t *wg, const supervision_verdict_t *verdict);
bool watchdog_gate_peek_monitor(watchdog_gate_t *wg,
                                uint32_t now_ms,
                                watchdog_monitor_status_t *out);
void watchdog_gate_eval(const watchdog_gate_t *wg,
                        program_flow_t *pf,
                        uint32_t now_ms,
                        safety_state_t state,
                        bool pre_checks_ok,
                        watchdog_eval_t *out);
void watchdog_gate_mark_refreshed(watchdog_gate_t *wg, uint32_t now_ms);

#endif /* WATCHDOG_GATE_H */
