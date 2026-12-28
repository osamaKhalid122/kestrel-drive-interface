/*
 * KDI-1 WP5 Ethernet - privileged BSP-side hook interface (WP5-local, Phase B)
 *
 * Assumption pending the Lead ruling on IR-WP5-01..05: eth_net is an unprivileged
 * task that touches only its own buffers (.kdi1_eth_net_data). Every ETH MAC/DMA
 * register access, every MDIO transaction, every GPIOB access (PB0 reset, PB1
 * INT_N flag) and every access to the DMA descriptor/buffer memory in SRAM1+SRAM2
 * is performed by a privileged BSP binding (WP1 SVC gateway) that implements the
 * hooks below. WP5 never dereferences ETH, GPIOB or DMA memory on target.
 *
 * The binding owns the MDIO clock divider (ETH_MACMDIOAR CR) and the bounded MDIO
 * busy wait; WP5 does not assume who owns the ETH clocks or the RMII selection
 * (IR-WP5-05). A hook returning false reports a bounded failure (timeout or bus
 * error); WP5 maps it to ETH_IF_ERR_MDIO_TIMEOUT or ETH_IF_ERR_BUS_ERROR.
 *
 * Host tests bind these hooks to tests/fakes/eth_bsp_fake.c.
 *
 * Citations:
 *   - RM0468 Rev 3 Section 63.11: ETH register offsets are relative to ETH base
 *     0x40028000.
 *   - RM0468 Rev 3 Section 11.4.7: GPIOx_BSRR; PB0 open-drain (KDI-1 rev D
 *     schematic, hardware lead).
 *   - Architecture v1.5 Section 7: DMA descriptors/buffers in SRAM1+SRAM2.
 */
#ifndef KDI1_ETH_BSP_IF_H
#define KDI1_ETH_BSP_IF_H

#include <stdbool.h>
#include <stdint.h>

#define ETH_BSP_RING_RX (0u)
#define ETH_BSP_RING_TX (1u)

/*
 * WP5-04 / KC-18: numeric per-MDIO-call time cap. UNVERIFIED until the WP1
 * binding cites the MDIO divider (ETH_MACMDIOAR CR) and eth_hclk.
 *
 * Frame length: IEEE 802.3 clause 22 management frame = 64 MDC bits including
 * the 32-bit preamble. Clause 45 MMD access through REGCR/ADDAR = 2 clause-22
 * frames per MMD register access, but each hook call below is one clause-22
 * frame; the 4 hook calls of one MMD access are counted separately by the
 * svc_eth_step budget.
 *
 * Divider (RM0468 Rev 3 Table 571 and ETH_MACMDIOAR CR[3:0]): with bit 11 = 0
 * the suggested CSR ranges keep MDC at approximately 1.0..2.5 MHz. Worst case
 * used here: MDC = 1.0 MHz, T_MDC = 1 us.
 *   clause-22 frame = 64 x 1 us = 64 us
 *   clause-45 MMD access = 2 x 64 us = 128 us
 * Margin: x1.5 for bus turnaround, hook call overhead and the bounded busy
 * poll granularity, rounded up:
 *   ETH_BSP_MDIO_OP_TIMEOUT_US = 128 us x 1.5 = 192 us -> 200 us per hook call.
 * The binding must return false (bounded failure) if its MDIO busy wait exceeds
 * ETH_BSP_MDIO_OP_TIMEOUT_US.
 */
#define ETH_BSP_MDIO_FRAME_BITS        (64u)
#define ETH_BSP_MDC_MIN_KHZ            (1000u)
#define ETH_BSP_MDIO_C22_FRAME_US      (64u)
#define ETH_BSP_MDIO_C45_ACCESS_US     (128u)
#define ETH_BSP_MDIO_OP_TIMEOUT_US     (200u)

typedef struct {
    /* Clause-22 MDIO, privileged, bounded. phy_addr 0..31, reg 0..31. */
    bool (*mdio_read)(uint8_t phy_addr, uint8_t reg, uint16_t *out_val);
    bool (*mdio_write)(uint8_t phy_addr, uint8_t reg, uint16_t val);
    /* PB0 ETH_PHY_RST_N open-drain: assert drives low, release makes high-Z. */
    void (*phy_reset_assert)(void);
    void (*phy_reset_release)(void);
    /* PB0 readback: true when ETH_PHY_RST_N is high (released). May be NULL; then
     * WP5 releases PB0 itself after the minimum low time. */
    bool (*phy_reset_is_released)(void);
    /* Monotonic milliseconds. */
    uint32_t (*tick_ms)(void);
    /* ETH register access by offset from ETH base. */
    bool (*mac_read)(uint32_t offset, uint32_t *out_val);
    bool (*mac_write)(uint32_t offset, uint32_t val);
    /* DMA descriptor word access in privileged SRAM1+SRAM2. word 0..3. */
    bool (*dma_desc_write)(uint32_t ring, uint32_t index, uint32_t word, uint32_t value);
    bool (*dma_desc_read)(uint32_t ring, uint32_t index, uint32_t word, uint32_t *out_value);
    /* Bus address of descriptor index (for list address and tail pointer). */
    bool (*dma_desc_addr)(uint32_t ring, uint32_t index, uint32_t *out_addr);
    /* Bus address of buffer index. */
    bool (*dma_buf_addr)(uint32_t ring, uint32_t index, uint32_t *out_addr);
    /* PB1 INT_N (EXTI1) flag: returns true once per interrupt and clears it.
     * The EXTI ISR only sets the flag; MDIO runs in eth_net task context. */
    bool (*int_flag_take)(void);
} eth_bsp_if_t;

/* Legacy name used by the PHY driver for the same hook table. */
typedef eth_bsp_if_t eth_hw_port_t;

#endif /* KDI1_ETH_BSP_IF_H */
