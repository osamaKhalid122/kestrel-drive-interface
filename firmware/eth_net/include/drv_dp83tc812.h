/*
 * KDI-1 WP5 Ethernet - DP83TC812 100BASE-T1 PHY driver public API (Phase A skeleton)
 *
 * Citations (TI SNLS654D, DP83TC812S-Q1/DP83TC812R-Q1, Rev D, July 2026):
 *   - Reset timing table: T6.1 minimum reset pulse width 720 ns; T6.2 reset to SMI
 *     ready (post-reset wait before MDC preamble) 1 ms.
 *   - Pin table, RESET_N: "Asserting this pin LOW for at least 1 us forces a reset".
 *   - Section 8.2.3 PHYIDR1 reset 0x2000; Section 8.2.4 PHYIDR2 reset 0xA271.
 *   - Section 7.4.11.1 and Section 8.2.95: MMD1_PMA_CTRL_2 (0x1834) bit 14,
 *     0 = Follower, 1 = Leader; reset value 0x8000.
 *   - Section 7.4.13.2-7.4.13.4: extended registers via REGCR (0x0D) / ADDAR (0x0E);
 *     MMD1 DEVAD = 00001 covers 0x1000-0x1FFF.
 *   - Section 8.2.2 BMSR bit 2 Link Status (latch low).
 *   - Section 8.2.7 MISR1 bit 5 Link Status Change interrupt enable, bit 13 status.
 *   - PB0 open-drain: KDI-1 rev D schematic, hardware lead (R22 10 kohm pull-up
 *     from ETH_PHY_RST_N to VDDMAC_PHY, no series resistor, no RC).
 */
#ifndef KDI1_DRV_DP83TC812_H
#define KDI1_DRV_DP83TC812_H

#include <stdbool.h>
#include <stdint.h>

#include "eth_if.h"
#include "eth_hw_port.h"

#define DP83TC812_REG_BMSR              (0x01u)
#define DP83TC812_REG_PHYIDR1           (0x02u)
#define DP83TC812_REG_PHYIDR2           (0x03u)
#define DP83TC812_REG_REGCR             (0x0Du)
#define DP83TC812_REG_ADDAR             (0x0Eu)
#define DP83TC812_REG_MISR1             (0x12u)
#define DP83TC812_BMSR_LINK_Msk         ((uint16_t)0x0004u) /* BMSR bit 2 */
#define DP83TC812_MISR1_LINK_CHG_EN_Msk ((uint16_t)0x0020u) /* MISR1 bit 5 */
#define DP83TC812_MMD1_DEVAD            (0x01u)
#define DP83TC812_REGCR_FUNC_ADDR       (0x0000u) /* function field 00: address */
#define DP83TC812_REGCR_FUNC_DATA       (0x4000u) /* function field 01: data, no post increment */
#define DP83TC812_CLAUSE22_REG_MAX      (31u)
#define DP83TC812_DEVAD_MAX             (31u)
#define DP83TC812_PHY_ADDR_MAX          (31u)
#define ETH_PHY_ROLE_LEADER_Msk         ((uint16_t)0x4000u) /* 0x1834 bit 14, from ETH_PHY_ROLE_LEADER_BIT */
#define ETH_PHY_ROLE_FOLLOWER_KEEP_Msk  ((uint16_t)0xBFFFu) /* all bits except 0x1834 bit 14 */

/* Reset timing. Guaranteed low time uses 2 ms so a 1 ms tick quantisation still
 * leaves >= 1 ms, which covers T6.1 (720 ns) and the 1 us pin-table figure. */
#define DP83TC812_RESET_LOW_MIN_MS      (2u)
#define DP83TC812_POST_RESET_WAIT_MS    (2u) /* >= T6.2 = 1 ms, tick-quantisation margin */

typedef enum {
    DP83TC812_RST_IDLE = 0u,     /* PB0 low (WP1 boot state), sequence not started */
    DP83TC812_RST_ASSERTED = 1u, /* PB0 driven low by WP5, low-time running */
    DP83TC812_RST_WAIT_SMI = 2u, /* PB0 released, T6.2 wait running */
    DP83TC812_RST_READY = 3u,    /* MDIO allowed */
    DP83TC812_RST_FAILED = 4u
} dp83tc812_reset_state_t;

typedef struct {
    const eth_hw_port_t      *port;
    uint8_t                   phy_addr;
    dp83tc812_reset_state_t   reset_state;
    uint32_t                  state_enter_ms;
    eth_role_t                role;
    uint16_t                  phy_id1;
    uint16_t                  phy_id2;
    bool                      phy_id_ok;
} dp83tc812_t;

eth_if_status_t dp83tc812_init(dp83tc812_t *phy, const eth_hw_port_t *port, uint8_t phy_addr);
eth_if_status_t dp83tc812_reset_start(dp83tc812_t *phy);
eth_if_status_t dp83tc812_reset_poll(dp83tc812_t *phy);
dp83tc812_reset_state_t dp83tc812_reset_state(const dp83tc812_t *phy);

eth_if_status_t dp83tc812_read_reg(dp83tc812_t *phy, uint8_t reg, uint16_t *out_val);
eth_if_status_t dp83tc812_write_reg(dp83tc812_t *phy, uint8_t reg, uint16_t val);
eth_if_status_t dp83tc812_read_mmd(dp83tc812_t *phy, uint8_t devad, uint16_t reg, uint16_t *out_val);
eth_if_status_t dp83tc812_write_mmd(dp83tc812_t *phy, uint8_t devad, uint16_t reg, uint16_t val);

eth_if_status_t dp83tc812_check_id(dp83tc812_t *phy);
eth_if_status_t dp83tc812_read_link(dp83tc812_t *phy, eth_link_state_t *out_link);
eth_if_status_t dp83tc812_enable_link_irq(dp83tc812_t *phy);
eth_if_status_t dp83tc812_set_role(dp83tc812_t *phy, eth_role_t role);

#endif /* KDI1_DRV_DP83TC812_H */
