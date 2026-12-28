#ifndef KDI1_CONTRACT_STUBS_H
#define KDI1_CONTRACT_STUBS_H

/**
 * @file contract_stubs.h
 * @brief Host unit-test control helpers for KDI-1 frozen contract stubs (v1.2).
 *
 * For host testing ONLY. Never linked into target firmware images.
 */

#include <stdbool.h>
#include <stdint.h>

#include "can_inv_if.h"
#include "eth_if.h"
#include "osal.h"
#include "service_port_if.h"
#include "supervision_if.h"
#include "telemetry_if.h"
#include "vbat_telemetry_if.h"

void osal_stub_reset(void);
void osal_stub_set_tick_ms(uint32_t tick_ms);
void osal_stub_advance_tick_ms(uint32_t delta_ms);
void osal_stub_set_current_task(osal_task_handle_t task);
void osal_stub_set_scheduler_started(bool started);

void vbat_telemetry_stub_reset(void);
void vbat_telemetry_stub_set_snapshot(const vbat_telemetry_snapshot_t *snap);
void vbat_telemetry_stub_set_safety_state(uint32_t state);

void can_inv_stub_reset(void);
void can_inv_stub_set_snapshot(const can_inv_snapshot_t *snap);
void can_inv_stub_set_eeprom_value(int32_t val, can_inv_status_t status);
uint32_t can_inv_stub_disable_count(void);
uint32_t can_inv_stub_clear_faults_count(void);

void eth_stub_reset(void);
void eth_stub_set_snapshot(const eth_snapshot_t *snap);
void eth_stub_set_reg_value(uint16_t val, eth_if_status_t status);

void service_port_stub_reset(void);
void service_port_stub_set_session(const service_session_status_t *st);
uint32_t service_port_stub_registered_cmd_count(void);

void supervision_stub_reset(void);
void supervision_stub_set_verdict(const supervision_verdict_t *v);
uint32_t supervision_stub_safety_checkin_count(supervision_safety_task_id_t task_id);
uint32_t supervision_stub_qm_checkin_count(supervision_qm_task_id_t task_id);

void telemetry_stub_reset(void);
void telemetry_stub_set_snapshot(const telemetry_snapshot_t *snap);

#endif /* KDI1_CONTRACT_STUBS_H */
