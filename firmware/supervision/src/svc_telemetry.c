#include "supervision_app.h"
#include "safety_ctrl.h"

#include <stddef.h>

/* Integration check: safety_state_t fits telemetry_safety_summary_t.state (0..5, KC-10) */
_Static_assert((uint32_t)SAFETY_STATE_FAULT_OFF == 5u,
               "WP2 safety_state_t upper bound mismatch with telemetry_if.h");

static supervision_bsp_ops_t s_bsp_ops;

uint32_t supervision_reset_reason_to_mask(const supervision_reset_reason_t *rr)
{
    uint32_t mask = TELEMETRY_RST_NONE;

    if (rr != NULL) {
        if (rr->por)   { mask |= TELEMETRY_RST_POR; }
        if (rr->pin)   { mask |= TELEMETRY_RST_PIN; }
        if (rr->sft)   { mask |= TELEMETRY_RST_SW; }
        if (rr->iwdg1) { mask |= TELEMETRY_RST_IWDG; }
        if (rr->wwdg1) { mask |= TELEMETRY_RST_WWDG; }
        if (rr->bor)   { mask |= TELEMETRY_RST_BOR; }
    }
    return mask;
}

void svc_telemetry_init(const supervision_bsp_ops_t *ops)
{
    if (ops != NULL) {
        s_bsp_ops = *ops;
    } else {
        s_bsp_ops.get_reset_reason = NULL;
        s_bsp_ops.get_ext_gpio_raw = NULL;
        s_bsp_ops.get_uptime_ms = NULL;
    }
}

telemetry_status_t telemetry_if_get_snapshot(telemetry_snapshot_t *out_snap)
{
    telemetry_status_t st = TELEMETRY_ERR_PARAM;

    if (out_snap != NULL) {
        const safety_status_t sc = safety_ctrl_get_status();

        const telemetry_snapshot_t zero_snap = { 0 };
        *out_snap = zero_snap;

        if (s_bsp_ops.get_uptime_ms != NULL) {
            out_snap->uptime_ms = s_bsp_ops.get_uptime_ms();
        } else {
            out_snap->uptime_ms = osal_tick_ms();
        }
        if (s_bsp_ops.get_reset_reason != NULL) {
            const supervision_reset_reason_t rr = s_bsp_ops.get_reset_reason();
            out_snap->reset_reason_mask = supervision_reset_reason_to_mask(&rr);
        }
        if (s_bsp_ops.get_ext_gpio_raw != NULL) {
            out_snap->ext_gpio_raw_mask = s_bsp_ops.get_ext_gpio_raw() & 0x07u;
        }

        out_snap->safety.state = (uint32_t)sc.state;
        out_snap->safety.fault_flags = sc.fault_flags;
        out_snap->safety.last_refusal = (uint32_t)sc.last_refusal;
        out_snap->safety.sequence = sc.sequence;
        out_snap->safety.lv_commanded = sc.lv_commanded;
        out_snap->safety.unlocked = sc.unlocked;
        out_snap->safety.revd_available = sc.revd_available;

        (void)vbat_telemetry_get(&out_snap->vbat);
        (void)can_inv_get_snapshot(&out_snap->can_inv);
        (void)eth_if_get_snapshot(&out_snap->eth);
        (void)supervision_get_latest_verdict(&out_snap->verdict);
        (void)service_port_get_session_status(&out_snap->service_session);

        st = TELEMETRY_OK;
    }
    return st;
}
