/*
 * KDI-1 WP4 CAN: implementation of frozen WP2 inverter_if.h (Phase A skeleton).
 *
 * Citations:
 *   - WP2 inverter_if.h WP2-ED-10: inverter_if_is_disabled_state() MUST return false
 *     while inverter_if_telemetry_present() is false.
 *   - WP2 inverter_if.h WP2-ED-15: non-blocking, bounded, no dynamic allocation.
 *   - inverter-interface-facts.md section 1.4: states, fault bits latch until Clear Faults
 *     ([INV-DOC-1] p.15-16, Table 3 p.7).
 *   - Architecture v1.5 section 12: SHUTDOWN waits for a non-enabled inverter state.
 *
 * "Disabled" is reported only for ReadyToSwitch (1), the documented "disabled, no latched
 * faults" state. Whether Init/Faulted should also count as non-enabled for SHUTDOWN is an
 * open question for the Lead.
 *
 * KC-01: no critical sections; reads go through the published snapshot copy.
 */
#include "inverter_if.h"

#include <stddef.h>
#include <string.h>

#include "can_inv_core.h"
#include "can_inv_if.h"

bool inverter_if_send_disable(void)
{
    return (can_inv_request_disable() == CAN_INV_OK);
}

bool inverter_if_telemetry_present(void)
{
    can_inv_snapshot_t s;
    bool present = false;

    /* On failure (latched INIT timeout, or seqlock retries exhausted) s is zeroed or
     * unspecified; treat telemetry as not present (fail-safe). */
    if (can_inv_get_snapshot(&s) != CAN_INV_OK) {
        (void)memset(&s, 0, sizeof(s));
    }
    present = s.telemetry_present;
    return present;
}

bool inverter_if_is_disabled_state(void)
{
    can_inv_snapshot_t s;
    bool disabled = false;

    if (can_inv_get_snapshot(&s) != CAN_INV_OK) {
        (void)memset(&s, 0, sizeof(s));
    }
    if (s.telemetry_present &&
        (s.inv_state == CAN_INV_STATE_READY_TO_SWITCH)) {
        disabled = true;
    }
    return disabled;
}

bool inverter_if_fault_active(void)
{
    can_inv_snapshot_t s;
    bool fault = false;

    if (can_inv_get_snapshot(&s) != CAN_INV_OK) {
        (void)memset(&s, 0, sizeof(s));
    }
    if (s.telemetry_present) {
        fault = (s.fault_bits != 0u) || (s.inv_state == CAN_INV_STATE_FAULTED) ||
                (s.inv_state == CAN_INV_STATE_FAULTING);
    }
    return fault;
}
