/*
 * KDI-1 WP4 CAN: bus-silent start and transceiver state policy (pure logic).
 *
 * Citations:
 *   - Architecture v1.5 section 14: missing or invalid config CRC means "not configured";
 *     while not configured FDCAN1 runs in bus monitoring mode (FDCAN_CCCR.MON = 1, not ASM),
 *     transceiver stays in standby (PD2 pulled up by R14) until LV_ENABLING. Once configured
 *     with a valid CRC the controller may leave monitoring mode, but transmits nothing until
 *     the LV feed sequence allows it.
 *   - RM0468 Rev 3 section 61.4 "Bus monitoring mode" (p.2512): MON = 1 receives valid frames
 *     but sends only recessive bits (ACK, error flags rerouted internally).
 *   - RM0468 Rev 3 section 61.4 "Restricted operation mode": ASM still acknowledges valid frames.
 *   - RM0468 Rev 3 section 61.5.6 (p.2569-2570): MON can only be set while CCE and INIT are set;
 *     it can be reset at any time. CCCR reset value 0x0000 0001 (INIT = 1).
 *   - Architecture v1.5 section 12: PD2 low (normal) from LV_ENABLING onward; PD2 standby in
 *     SAFE_OFF, STANDBY_LV_OFF and FAULT_OFF. The polled LV state is active in
 *     LV_ENABLING / LV_ON / SHUTDOWN (contract can_inv_if.h).
 *   - pinmap.md section 3.8: TCAN1044 powers up in standby, STB high = standby.
 */
#ifndef KDI1_CAN_INV_BUS_SILENT_H
#define KDI1_CAN_INV_BUS_SILENT_H

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    bool configured;       /* valid CRC config block loaded and bitrate accepted */
    bool lv_active;        /* polled safety_ctrl state is LV_ENABLING/LV_ON/SHUTDOWN */
    bool bus_off;          /* FDCAN reports bus-off */
} can_inv_bus_inputs_t;

typedef struct {
    bool monitoring_mode;    /* required CCCR.MON */
    bool tx_allowed;         /* frames may be queued to the Tx FIFO */
    bool transceiver_normal; /* PD2 low requested (applied by can_inv via bsp_pd2_set_standby) */
} can_inv_bus_outputs_t;

/* Evaluate the required bus/transceiver state. NULL pointers are ignored (no write). */
void can_inv_bus_silent_eval(const can_inv_bus_inputs_t *in, can_inv_bus_outputs_t *out);

#endif /* KDI1_CAN_INV_BUS_SILENT_H */
