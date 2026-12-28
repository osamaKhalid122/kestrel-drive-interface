#ifndef KDI1_ETH_IF_H
#define KDI1_ETH_IF_H

/**
 * @file eth_if.h
 * @brief Frozen Ethernet 100BASE-T1 link bring-up contract v1.1 (WP5).
 *
 * Ownership:
 *   - Implemented by: WP5 Ethernet (eth_net task, prio 3, QM).
 *   - Consumed by: WP6 Service Port (status, phy dump, phy role), WP7 Supervision
 *     (QM degradation only via supervision_if.h), telemetry aggregator.
 *   - Freeze rule: changes require Firmware Lead approval.
 *
 * Architecture citations:
 *   - Architecture v1.5 section 8: Link bring-up ONLY for v1 (DP83TC812 PHY reset
 *     T6.2 >= 1 ms per SNLS654D, PHYIDR 0x2000/0xA271 verification, link state,
 *     Follower/Leader role via MMD/reg 0x1834 bit 14 per SNLS654D sec 7.4.11).
 *   - Architecture v1.5 section 7: ETH DMA descriptors/buffers in SRAM1+SRAM2
 *     (0x3000 0000, 32 KB non-cacheable shareable XN); ES0491 workarounds.
 *   - Architecture v1.5 section 8 & D7: NO LV enable authority and NO Ethernet
 *     control path in v1. eth_net is QM and never withholds IWDG refresh (sec 11.3).
 */

#include <stdbool.h>
#include <stdint.h>

/** @brief Expected DP83TC812 PHY identifier registers (architecture v1.5 sec 8; SNLS654D). */
#define ETH_PHY_EXPECTED_ID1            (0x2000u)
#define ETH_PHY_EXPECTED_ID2            (0xA271u)

/** @brief DP83TC812 role register and Leader bit (SNLS654D sec 7.4.11; arch v1.5 sec 8). */
#define ETH_PHY_ROLE_REG_ADDR           (0x1834u)
#define ETH_PHY_ROLE_LEADER_BIT         (14u)

/** @brief Minimum PHY reset pulse/wait time T6.2 = 1 ms (SNLS654D; arch v1.5 sec 8). */
#define ETH_PHY_RESET_WAIT_MS           (1u)

/** @brief Maximum telemetry payload size (bytes): UDP over 1500 B Ethernet MTU (KC-09). */
#define ETH_IF_MAX_PAYLOAD              (1472u)

/** @brief Status / error codes for WP5 Ethernet API. */
typedef enum {
    ETH_IF_OK = 0u,
    ETH_IF_ERR_PARAM = 1u,
    ETH_IF_ERR_NOT_INIT = 2u,
    ETH_IF_ERR_MDIO_TIMEOUT = 3u,
    ETH_IF_ERR_PHY_ID_MISMATCH = 4u,
    ETH_IF_ERR_BUS_ERROR = 5u,
    ETH_IF_ERR_UNSUPPORTED = 6u
} eth_if_status_t;

/** @brief 100BASE-T1 PHY role (architecture v1.5 sec 8, 22.1: default Follower). */
typedef enum {
    ETH_ROLE_FOLLOWER = 0u,
    ETH_ROLE_LEADER = 1u
} eth_role_t;

/** @brief Ethernet link state. */
typedef enum {
    ETH_LINK_DOWN = 0u,
    ETH_LINK_UP = 1u,
    ETH_LINK_ERROR = 2u
} eth_link_state_t;

/**
 * @brief Read-only snapshot of PHY and link status (double-buffered / seqlock).
 *
 * Ordered widest-to-narrowest.
 */
typedef struct {
    uint32_t         sequence;        /**< Monotonic snapshot update counter. */
    uint32_t         link_up_count;   /**< Number of DOWN->UP transitions since boot. */
    uint32_t         link_down_count; /**< Number of UP->DOWN transitions since boot. */
    uint32_t         bus_error_count; /**< ETH DMA bus errors recovered (ES0491 2.24.2). */
    eth_link_state_t link_state;      /**< Current link state. */
    eth_role_t       role;            /**< Active 100BASE-T1 role (default Follower). */
    uint16_t         phy_id1;         /**< Read PHYIDR1 (expected 0x2000). */
    uint16_t         phy_id2;         /**< Read PHYIDR2 (expected 0xA271). */
    bool             phy_id_ok;       /**< True if PHYIDR1/2 match DP83TC812. */
    bool             int_pending;     /**< True if PB1 EXTI1 PHY INT_N flagged. */
} eth_snapshot_t;

/**
 * @brief Read latest Ethernet PHY and link snapshot without blocking.
 * @param out_snap Destination snapshot pointer (non-null).
 * @context Any unprivileged task context. Non-blocking, O(1).
 */
eth_if_status_t eth_if_get_snapshot(eth_snapshot_t *out_snap);

/**
 * @brief Switch 100BASE-T1 PHY role between Follower and Leader (0x1834 bit 14).
 * @param role Desired role (ETH_ROLE_FOLLOWER or ETH_ROLE_LEADER).
 * @context service task (prio 2) via eth_net queue/request. Never from ISR or safety_ctrl.
 */
eth_if_status_t eth_if_set_role(eth_role_t role);

/**
 * @brief Read a Clause-22 MDIO register from the DP83TC812 (for service-port phy dump).
 * @param reg_addr  5-bit Clause-22 register address (0..31).
 * @param out_val   Receives 16-bit register value.
 * @context service task (prio 2) only. Bounded MDIO timeout. Never from ISR.
 */
eth_if_status_t eth_if_phy_read_reg(uint8_t reg_addr, uint16_t *out_val);

/**
 * @brief Read an extended MMD register from the DP83TC812 (Clause-45 over Clause-22).
 * @param devad     5-bit MMD device address (e.g. 0x1F).
 * @param reg_addr  16-bit MMD register address (e.g. 0x1834).
 * @param out_val   Receives 16-bit register value.
 * @context service task (prio 2) only. Bounded MDIO timeout. Never from ISR.
 */
eth_if_status_t eth_if_phy_read_mmd(uint8_t devad, uint16_t reg_addr, uint16_t *out_val);

/**
 * @brief Publish a read-only telemetry payload over Ethernet (v1 stub: returns ETH_IF_ERR_UNSUPPORTED).
 *
 * Retained in the frozen contract so future Ethernet protocol additions do not
 * break callers. No Ethernet control or LV enable path is permitted (sec 8, D7).
 *
 * @param payload     Pointer to serialized telemetry bytes (non-null).
 * @param payload_len Length in bytes (1..ETH_IF_MAX_PAYLOAD; > ETH_IF_MAX_PAYLOAD returns ETH_IF_ERR_PARAM).
 * @context eth_net or service task (QM only). Never from ISR or safety_ctrl.
 */
eth_if_status_t eth_if_publish_telemetry(const uint8_t *payload, uint32_t payload_len);

#endif /* KDI1_ETH_IF_H */
