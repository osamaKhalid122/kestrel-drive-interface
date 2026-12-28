/* KDI-1 WP5 host fake of the privileged BSP hook interface (eth_bsp_if.h). */
#ifndef KDI1_ETH_BSP_FAKE_H
#define KDI1_ETH_BSP_FAKE_H

#include <stdbool.h>
#include <stdint.h>

#include "eth_bsp_if.h"

#define ETH_BSP_FAKE_REGS 0x1200u

extern uint32_t eth_bsp_fake_regs[ETH_BSP_FAKE_REGS / 4u];
extern uint32_t eth_bsp_fake_rx_desc[8][4];
extern uint32_t eth_bsp_fake_tx_desc[4][4];
extern uint32_t eth_bsp_fake_fail_mac_after; /* countdown of MAC accesses before failure; UINT32_MAX never */
extern bool eth_bsp_fake_swr_stuck;
extern uint32_t eth_bsp_fake_swr_delay_reads;
extern uint32_t eth_bsp_fake_dmamr_read_count;
extern bool eth_bsp_fake_int_flag;
extern bool eth_bsp_fake_rst_released;
extern bool eth_bsp_fake_use_readback;
extern uint32_t eth_bsp_fake_release_count;
extern uint32_t eth_bsp_fake_assert_count;
extern uint32_t eth_bsp_fake_bad_align;
extern uint32_t eth_bsp_fake_desc_align_ring;
extern bool eth_bsp_fake_fail_tail;
extern bool eth_bsp_fake_fail_buf[2];
extern uint32_t eth_bsp_fake_tx_buf_align;
extern bool eth_bsp_fake_fail_tx_base;
extern bool eth_bsp_fake_fail_rx_base;

/* WP5-06: BSP MDIO call counters (reads, writes) seen by the fake hooks. */
extern uint32_t eth_bsp_fake_mdio_read_count;
extern uint32_t eth_bsp_fake_mdio_write_count;
/* WP5-07: one-shot hook; when set, the next MDIO read of hook_reg calls it once. */
extern void (*eth_bsp_fake_mdio_read_hook)(void);
extern uint8_t eth_bsp_fake_mdio_read_hook_reg;

const eth_bsp_if_t *eth_bsp_fake_if(void);
void eth_bsp_fake_reset(void);

#endif /* KDI1_ETH_BSP_FAKE_H */
