#include "drv_dp83tc812.h"

#include <stddef.h>

/* Phase A skeleton: reset state machine, ID check, role RMW and bounded MDIO
 * argument checks. MMD sequencing follows SNLS654D Section 7.4.13.3/7.4.13.4. */

static bool phy_port_valid(const eth_hw_port_t *port)
{
    bool ok = false;
    if (port != NULL) {
        ok = (port->mdio_read != NULL) && (port->mdio_write != NULL) &&
             (port->phy_reset_assert != NULL) && (port->phy_reset_release != NULL) &&
             (port->tick_ms != NULL);
    }
    return ok;
}

static bool phy_ready(const dp83tc812_t *phy)
{
    /* Callers reject a NULL phy before calling phy_ready(). */
    return (phy->port != NULL) && (phy->reset_state == DP83TC812_RST_READY);
}

/* Wrap-safe elapsed time (unsigned subtraction, CERT INT30-C). */
static bool elapsed_at_least(uint32_t now, uint32_t start, uint32_t span_ms)
{
    return (uint32_t)(now - start) >= span_ms;
}

eth_if_status_t dp83tc812_init(dp83tc812_t *phy, const eth_hw_port_t *port, uint8_t phy_addr)
{
    eth_if_status_t st = ETH_IF_ERR_PARAM;
    if ((phy != NULL) && phy_port_valid(port) && (phy_addr <= DP83TC812_PHY_ADDR_MAX)) {
        phy->port = port;
        phy->phy_addr = phy_addr;
        phy->reset_state = DP83TC812_RST_IDLE;
        phy->state_enter_ms = 0u;
        phy->role = ETH_ROLE_FOLLOWER;
        phy->phy_id1 = 0u;
        phy->phy_id2 = 0u;
        phy->phy_id_ok = false;
        st = ETH_IF_OK;
    }
    return st;
}

eth_if_status_t dp83tc812_reset_start(dp83tc812_t *phy)
{
    eth_if_status_t st = ETH_IF_ERR_PARAM;
    if ((phy != NULL) && (phy->port != NULL)) {
        phy->state_enter_ms = phy->port->tick_ms();
        if ((phy->port->phy_reset_is_released != NULL) && phy->port->phy_reset_is_released()) {
            /* WP1 already released PB0 before eth_net ran. Do not re-assert: wait the
             * post-reset time T6.2 (SNLS654D, 1 ms) from this observation. The low time
             * before WP1's release is WP1's responsibility (IR-WP5-04). */
            phy->reset_state = DP83TC812_RST_WAIT_SMI;
        } else {
            /* Hold low: idempotent, PB0 is already open-drain low from WP1 boot init.
             * The low time is counted from here. WP1 asserted PB0 before the scheduler
             * started, so the low time counted from WP1's assert is at least this long. */
            phy->port->phy_reset_assert();
            phy->reset_state = DP83TC812_RST_ASSERTED;
        }
        st = ETH_IF_OK;
    }
    return st;
}

eth_if_status_t dp83tc812_reset_poll(dp83tc812_t *phy)
{
    eth_if_status_t st = ETH_IF_ERR_PARAM;
    if ((phy != NULL) && (phy->port != NULL)) {
        uint32_t now = phy->port->tick_ms();
        st = ETH_IF_OK;
        if (phy->reset_state == DP83TC812_RST_ASSERTED) {
            if ((phy->port->phy_reset_is_released != NULL) && phy->port->phy_reset_is_released()) {
                /* Released by WP1: start the T6.2 wait from the observation. */
                phy->state_enter_ms = now;
                phy->reset_state = DP83TC812_RST_WAIT_SMI;
            } else if (elapsed_at_least(now, phy->state_enter_ms, DP83TC812_RESET_LOW_MIN_MS)) {
                /* Open-drain release: BSRR set makes PB0 high-Z; R22 pulls RESET_N high. */
                phy->port->phy_reset_release();
                phy->state_enter_ms = now;
                phy->reset_state = DP83TC812_RST_WAIT_SMI;
            } else {
                /* Still inside the minimum low time. */
            }
        } else if (phy->reset_state == DP83TC812_RST_WAIT_SMI) {
            if (elapsed_at_least(now, phy->state_enter_ms, DP83TC812_POST_RESET_WAIT_MS)) {
                phy->reset_state = DP83TC812_RST_READY;
            }
        } else {
            /* IDLE, READY or FAILED: nothing to advance. */
        }
    }
    return st;
}

dp83tc812_reset_state_t dp83tc812_reset_state(const dp83tc812_t *phy)
{
    dp83tc812_reset_state_t s = DP83TC812_RST_FAILED;
    if (phy != NULL) {
        s = phy->reset_state;
    }
    return s;
}

eth_if_status_t dp83tc812_read_reg(dp83tc812_t *phy, uint8_t reg, uint16_t *out_val)
{
    eth_if_status_t st;
    if ((phy == NULL) || (out_val == NULL) || (reg > DP83TC812_CLAUSE22_REG_MAX)) {
        st = ETH_IF_ERR_PARAM;
    } else if (!phy_ready(phy)) {
        st = ETH_IF_ERR_NOT_INIT;
    } else if (!phy->port->mdio_read(phy->phy_addr, reg, out_val)) {
        st = ETH_IF_ERR_MDIO_TIMEOUT;
    } else {
        st = ETH_IF_OK;
    }
    return st;
}

eth_if_status_t dp83tc812_write_reg(dp83tc812_t *phy, uint8_t reg, uint16_t val)
{
    eth_if_status_t st;
    if ((phy == NULL) || (reg > DP83TC812_CLAUSE22_REG_MAX)) {
        st = ETH_IF_ERR_PARAM;
    } else if (!phy_ready(phy)) {
        st = ETH_IF_ERR_NOT_INIT;
    } else if (!phy->port->mdio_write(phy->phy_addr, reg, val)) {
        st = ETH_IF_ERR_MDIO_TIMEOUT;
    } else {
        st = ETH_IF_OK;
    }
    return st;
}

static eth_if_status_t mmd_select(dp83tc812_t *phy, uint8_t devad, uint16_t reg)
{
    eth_if_status_t st = dp83tc812_write_reg(phy, DP83TC812_REG_REGCR,
                                             (uint16_t)(DP83TC812_REGCR_FUNC_ADDR | (uint16_t)devad));
    if (st == ETH_IF_OK) {
        st = dp83tc812_write_reg(phy, DP83TC812_REG_ADDAR, reg);
    }
    if (st == ETH_IF_OK) {
        st = dp83tc812_write_reg(phy, DP83TC812_REG_REGCR,
                                 (uint16_t)(DP83TC812_REGCR_FUNC_DATA | (uint16_t)devad));
    }
    return st;
}

eth_if_status_t dp83tc812_read_mmd(dp83tc812_t *phy, uint8_t devad, uint16_t reg, uint16_t *out_val)
{
    eth_if_status_t st;
    if ((devad > DP83TC812_DEVAD_MAX) || (out_val == NULL)) {
        st = ETH_IF_ERR_PARAM;
    } else {
        st = mmd_select(phy, devad, reg);
        if (st == ETH_IF_OK) {
            st = dp83tc812_read_reg(phy, DP83TC812_REG_ADDAR, out_val);
        }
    }
    return st;
}

eth_if_status_t dp83tc812_write_mmd(dp83tc812_t *phy, uint8_t devad, uint16_t reg, uint16_t val)
{
    eth_if_status_t st;
    if (devad > DP83TC812_DEVAD_MAX) {
        st = ETH_IF_ERR_PARAM;
    } else {
        st = mmd_select(phy, devad, reg);
        if (st == ETH_IF_OK) {
            st = dp83tc812_write_reg(phy, DP83TC812_REG_ADDAR, val);
        }
    }
    return st;
}

eth_if_status_t dp83tc812_check_id(dp83tc812_t *phy)
{
    eth_if_status_t st;
    uint16_t id1 = 0u;
    uint16_t id2 = 0u;
    if (phy == NULL) {
        st = ETH_IF_ERR_PARAM;
    } else {
        st = dp83tc812_read_reg(phy, DP83TC812_REG_PHYIDR1, &id1);
        if (st == ETH_IF_OK) {
            st = dp83tc812_read_reg(phy, DP83TC812_REG_PHYIDR2, &id2);
        }
        if (st == ETH_IF_OK) {
            phy->phy_id1 = id1;
            phy->phy_id2 = id2;
            phy->phy_id_ok = (id1 == ETH_PHY_EXPECTED_ID1) && (id2 == ETH_PHY_EXPECTED_ID2);
            if (!phy->phy_id_ok) {
                st = ETH_IF_ERR_PHY_ID_MISMATCH;
            }
        }
    }
    return st;
}

eth_if_status_t dp83tc812_read_link(dp83tc812_t *phy, eth_link_state_t *out_link)
{
    eth_if_status_t st;
    uint16_t bmsr = 0u;
    if (out_link == NULL) {
        st = ETH_IF_ERR_PARAM;
    } else {
        /* BMSR bit 2 is latch-low (SNLS654D Section 8.2.2): read twice, use second. */
        st = dp83tc812_read_reg(phy, DP83TC812_REG_BMSR, &bmsr);
        if (st == ETH_IF_OK) {
            st = dp83tc812_read_reg(phy, DP83TC812_REG_BMSR, &bmsr);
        }
        if (st == ETH_IF_OK) {
            *out_link = ((bmsr & DP83TC812_BMSR_LINK_Msk) != 0u) ? ETH_LINK_UP : ETH_LINK_DOWN;
        } else {
            *out_link = ETH_LINK_ERROR;
        }
    }
    return st;
}

eth_if_status_t dp83tc812_enable_link_irq(dp83tc812_t *phy)
{
    uint16_t misr1 = 0u;
    eth_if_status_t st = dp83tc812_read_reg(phy, DP83TC812_REG_MISR1, &misr1);
    if (st == ETH_IF_OK) {
        misr1 = (uint16_t)(misr1 | DP83TC812_MISR1_LINK_CHG_EN_Msk);
        st = dp83tc812_write_reg(phy, DP83TC812_REG_MISR1, misr1);
    }
    return st;
}

eth_if_status_t dp83tc812_set_role(dp83tc812_t *phy, eth_role_t role)
{
    eth_if_status_t st;
    uint16_t val = 0u;
    if ((role != ETH_ROLE_FOLLOWER) && (role != ETH_ROLE_LEADER)) {
        st = ETH_IF_ERR_PARAM;
    } else {
        st = dp83tc812_read_mmd(phy, DP83TC812_MMD1_DEVAD, ETH_PHY_ROLE_REG_ADDR, &val);
        if (st == ETH_IF_OK) {
            if (role == ETH_ROLE_LEADER) {
                val = (uint16_t)(val | ETH_PHY_ROLE_LEADER_Msk);
            } else {
                val = (uint16_t)(val & ETH_PHY_ROLE_FOLLOWER_KEEP_Msk);
            }
            st = dp83tc812_write_mmd(phy, DP83TC812_MMD1_DEVAD, ETH_PHY_ROLE_REG_ADDR, val);
        }
        if (st == ETH_IF_OK) {
            phy->role = role;
        }
    }
    return st;
}
