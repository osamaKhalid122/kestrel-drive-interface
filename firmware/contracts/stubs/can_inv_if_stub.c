#include "can_inv_if.h"
#include "contract_stubs.h"

#include <string.h>

static can_inv_snapshot_t s_snap;
static int32_t            s_eeprom_val = 0;
static can_inv_status_t   s_eeprom_status = CAN_INV_OK;
static uint32_t           s_disable_count = 0u;
static uint32_t           s_clear_count = 0u;

void can_inv_stub_reset(void)
{
    (void)memset(&s_snap, 0, sizeof(s_snap));
    s_snap.inv_state = CAN_INV_STATE_UNKNOWN;
    s_snap.bitrate_bps = CAN_INV_DEFAULT_BITRATE_BPS;
    s_snap.bus_monitoring_mode = true;
    s_eeprom_val = 0;
    s_eeprom_status = CAN_INV_OK;
    s_disable_count = 0u;
    s_clear_count = 0u;
}

void can_inv_stub_set_snapshot(const can_inv_snapshot_t *snap)
{
    if (snap != NULL) {
        s_snap = *snap;
    }
}

void can_inv_stub_set_eeprom_value(int32_t val, can_inv_status_t status)
{
    s_eeprom_val = val;
    s_eeprom_status = status;
}

uint32_t can_inv_stub_disable_count(void)
{
    return s_disable_count;
}

uint32_t can_inv_stub_clear_faults_count(void)
{
    return s_clear_count;
}

can_inv_status_t can_inv_get_snapshot(can_inv_snapshot_t *out_snap)
{
    if (out_snap == NULL) {
        return CAN_INV_ERR_PARAM;
    }
    *out_snap = s_snap;
    return CAN_INV_OK;
}

can_inv_status_t can_inv_request_disable(void)
{
    s_disable_count += 1u;
    return CAN_INV_OK;
}

can_inv_status_t can_inv_request_clear_faults(void)
{
    if (s_snap.inv_state != CAN_INV_STATE_FAULTED) {
        return CAN_INV_ERR_WRONG_STATE;
    }
    s_clear_count += 1u;
    return CAN_INV_OK;
}

can_inv_status_t can_inv_eeprom_get(uint8_t field_id,
                                    int32_t *out_value,
                                    uint32_t timeout_ms)
{
    (void)field_id;
    if ((out_value == NULL) || (timeout_ms == 0u) ||
        (timeout_ms > CAN_INV_EEPROM_MAX_TIMEOUT_MS)) {
        return CAN_INV_ERR_PARAM;
    }
    if (s_snap.inv_state != CAN_INV_STATE_READY_TO_SWITCH) {
        return CAN_INV_ERR_WRONG_STATE;
    }
    *out_value = s_eeprom_val;
    return s_eeprom_status;
}

can_inv_status_t can_inv_eeprom_set(uint8_t field_id,
                                    int32_t value,
                                    uint32_t timeout_ms)
{
    (void)field_id;
    (void)value;
    (void)timeout_ms;
    return CAN_INV_ERR_UNSUPPORTED;
}

can_inv_status_t can_inv_set_bus_config(const can_inv_bus_cfg_t *cfg, bool lv_is_off)
{
    if (cfg == NULL) {
        return CAN_INV_ERR_PARAM;
    }
    if (!lv_is_off) {
        return CAN_INV_ERR_LV_NOT_OFF;
    }
    if ((cfg->bitrate_bps != CAN_INV_RATE_125K) &&
        (cfg->bitrate_bps != CAN_INV_RATE_250K) &&
        (cfg->bitrate_bps != CAN_INV_RATE_500K) &&
        (cfg->bitrate_bps != CAN_INV_RATE_1000K)) {
        return CAN_INV_ERR_PARAM;
    }
    s_snap.bitrate_bps = (uint32_t)cfg->bitrate_bps;
    s_snap.fd_enabled = cfg->fd_enable;
    s_snap.configured = true;
    s_snap.bus_monitoring_mode = false;
    return CAN_INV_OK;
}
