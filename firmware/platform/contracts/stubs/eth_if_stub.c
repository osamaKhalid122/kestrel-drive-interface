#include "eth_if.h"
#include "contract_stubs.h"

#include <string.h>

static eth_snapshot_t  s_snap;
static uint16_t        s_reg_val = 0u;
static eth_if_status_t s_reg_status = ETH_IF_OK;

void eth_stub_reset(void)
{
    (void)memset(&s_snap, 0, sizeof(s_snap));
    s_snap.link_state = ETH_LINK_DOWN;
    s_snap.role = ETH_ROLE_FOLLOWER;
    s_snap.phy_id1 = ETH_PHY_EXPECTED_ID1;
    s_snap.phy_id2 = ETH_PHY_EXPECTED_ID2;
    s_snap.phy_id_ok = true;
    s_reg_val = 0u;
    s_reg_status = ETH_IF_OK;
}

void eth_stub_set_snapshot(const eth_snapshot_t *snap)
{
    if (snap != NULL) {
        s_snap = *snap;
    }
}

void eth_stub_set_reg_value(uint16_t val, eth_if_status_t status)
{
    s_reg_val = val;
    s_reg_status = status;
}

eth_if_status_t eth_if_get_snapshot(eth_snapshot_t *out_snap)
{
    if (out_snap == NULL) {
        return ETH_IF_ERR_PARAM;
    }
    *out_snap = s_snap;
    return ETH_IF_OK;
}

eth_if_status_t eth_if_set_role(eth_role_t role)
{
    if ((role != ETH_ROLE_FOLLOWER) && (role != ETH_ROLE_LEADER)) {
        return ETH_IF_ERR_PARAM;
    }
    s_snap.role = role;
    return ETH_IF_OK;
}

eth_if_status_t eth_if_phy_read_reg(uint8_t reg_addr, uint16_t *out_val)
{
    if ((out_val == NULL) || (reg_addr > 31u)) {
        return ETH_IF_ERR_PARAM;
    }
    *out_val = s_reg_val;
    return s_reg_status;
}

eth_if_status_t eth_if_phy_read_mmd(uint8_t devad, uint16_t reg_addr, uint16_t *out_val)
{
    (void)reg_addr;
    if ((out_val == NULL) || (devad > 31u)) {
        return ETH_IF_ERR_PARAM;
    }
    *out_val = s_reg_val;
    return s_reg_status;
}

eth_if_status_t eth_if_publish_telemetry(const uint8_t *payload, uint32_t payload_len)
{
    if ((payload == NULL) || (payload_len == 0u) || (payload_len > ETH_IF_MAX_PAYLOAD)) {
        return ETH_IF_ERR_PARAM;
    }
    return ETH_IF_ERR_UNSUPPORTED;
}
