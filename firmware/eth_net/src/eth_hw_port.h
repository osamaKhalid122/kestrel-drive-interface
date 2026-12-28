/*
 * KDI-1 WP5 Ethernet - compatibility include. The hook table moved to the
 * WP5-local privileged BSP interface include/eth_bsp_if.h (Phase B).
 */
#ifndef KDI1_ETH_HW_PORT_H
#define KDI1_ETH_HW_PORT_H

#include "eth_bsp_if.h"

#define ETH_MAC_BASE_ADDR          (0x40028000u) /* RM0468 Rev 3 memory map, 0x40028000-0x400293FF */
#define ETH_MACMDIOAR_OFFSET       (0x0200u)     /* RM0468 Rev 3, MDIO address register */
#define ETH_MACMDIODR_OFFSET       (0x0204u)     /* RM0468 Rev 3, MDIO data register */

#define ETH_GPIOB_BASE_ADDR        (0x58020400u) /* RM0468 Rev 3 Table 7 */
#define ETH_GPIOB_BSRR_OFFSET      (0x18u)       /* RM0468 Rev 3 Section 11.4.7 */
#define ETH_PHY_RST_BSRR_RELEASE   (0x00000001u) /* PB0 set: open-drain releases, R22 pulls high */
#define ETH_PHY_RST_BSRR_ASSERT    (0x00010000u) /* PB0 reset (bit 16): open-drain drives low */

#endif /* KDI1_ETH_HW_PORT_H */
