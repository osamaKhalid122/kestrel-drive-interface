#ifndef KDI1_SERVICE_CMDS_H
#define KDI1_SERVICE_CMDS_H

/**
 * @file service_cmds.h
 * @brief WP6 v1 command set registration and bounded line framer/tokenizer API.
 *
 * Citations:
 *   - Architecture v1.5 section 15 command table (EEPROM get only; CD-04).
 *   - CD-08: MAX_CMDS 24, MAX_LINE_BYTES 128, MAX_ARGS 8.
 *   - D5: torque/velocity rejected. D6: 30 s session timeout. D7: unlock mandatory.
 *   - D8: no dfu in v1.
 */

#include "service_hooks_cfg.h"
#include <stdbool.h>
#include <stdint.h>

#include "service_port_if.h"

/**
 * @brief Register the built-in v1 command set in the static command table.
 *
 * Registers: help, info, status, unlock, lv, fault, inv, can, vbat, phy, gpio,
 * log, reboot, dfu (14 entries; "inv" dispatches "inv cmd" and "inv eeprom get").
 * "inv eeprom set" is NOT offered (CD-04) and is rejected as an unknown command.
 *
 * @context Pre-scheduler init, after service_port_init(). Never from ISR.
 */
service_port_status_t service_cmds_register_all(void);

#endif /* KDI1_SERVICE_CMDS_H */
