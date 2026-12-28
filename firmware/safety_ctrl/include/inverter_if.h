#ifndef INVERTER_IF_H
#define INVERTER_IF_H

#include <stdbool.h>

/*
 * 48 V motor inverter CAN interface (WP4 can_inv -> WP2 safety_ctrl).
 *
 * WP2-ED-10:
 *   - inverter_if_is_disabled_state() MUST return false while
 *     inverter_if_telemetry_present() is false (telemetry loss cannot forge
 *     a clean disabled acknowledgment during SHUTDOWN).
 * WP2-ED-15:
 *   - Non-blocking, deterministic bounded execution, zero dynamic allocation.
 */
bool inverter_if_send_disable(void);
bool inverter_if_telemetry_present(void);
bool inverter_if_is_disabled_state(void);
bool inverter_if_fault_active(void);

#endif /* INVERTER_IF_H */
