/*
 * KDI-1 WP4 CAN: bus-silent start policy. See can_inv_bus_silent.h for citations.
 *
 *  configured | lv_active | bus_off | MON | TX allowed | transceiver
 *  -----------+-----------+---------+-----+------------+------------
 *  false      | x         | x       | 1   | no         | standby (unless lv_active; see note)
 *  true       | false     | x       | 0   | no         | standby
 *  true       | true      | false   | 0   | yes        | normal
 *  true       | true      | true    | 0   | no         | normal
 *
 * Note: the transceiver follows lv_active only, as section 12 ties PD2 to the LV state
 * machine, not to the configuration. An unconfigured board in LV_ENABLING can receive
 * (MON = 1 sends nothing, not even ACK). Whether LV enable should be refused while not
 * configured is an open question for the Lead.
 */
#include "can_inv_bus_silent.h"

#include <stddef.h>

void can_inv_bus_silent_eval(const can_inv_bus_inputs_t *in, can_inv_bus_outputs_t *out)
{
    if ((in != NULL) && (out != NULL)) {
        out->monitoring_mode = !in->configured;
        out->transceiver_normal = in->lv_active;
        out->tx_allowed = in->configured && in->lv_active && (!in->bus_off);
    }
}
