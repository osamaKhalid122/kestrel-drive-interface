#if defined(ETH_NET_HOST_TEST) && defined(BUILD_PROFILE_RELEASE)
#error "ETH_NET_HOST_TEST hooks must not be compiled in a RELEASE build"
#endif
#include "eth_bsp_fake.h"

#include <stddef.h>

#include "drv_eth_mac.h"

uint32_t eth_bsp_fake_regs[ETH_BSP_FAKE_REGS / 4u];
uint32_t eth_bsp_fake_rx_desc[8][4];
uint32_t eth_bsp_fake_tx_desc[4][4];
uint32_t eth_bsp_fake_fail_mac_after;
bool eth_bsp_fake_swr_stuck;
/* Bounded-loop tests: DMAMR reads that still return SWR set before the reset
 * completes (0: completes on the first read, as before), and a DMAMR read count. */
uint32_t eth_bsp_fake_swr_delay_reads;
uint32_t eth_bsp_fake_dmamr_read_count;
bool eth_bsp_fake_int_flag;
bool eth_bsp_fake_rst_released;
bool eth_bsp_fake_use_readback;
uint32_t eth_bsp_fake_release_count;
uint32_t eth_bsp_fake_assert_count;
uint32_t eth_bsp_fake_bad_align;
uint32_t eth_bsp_fake_desc_align_ring; /* 0 none, 1 RX base, 2 TX base */
bool eth_bsp_fake_fail_tail;
bool eth_bsp_fake_fail_buf[2];
uint32_t eth_bsp_fake_tx_buf_align;
bool eth_bsp_fake_fail_tx_base;
bool eth_bsp_fake_fail_rx_base;

static bool mac_fail(void)
{
    bool fail = false;
    if (eth_bsp_fake_fail_mac_after != UINT32_MAX) {
        if (eth_bsp_fake_fail_mac_after == 0u) {
            fail = true;
        } else {
            eth_bsp_fake_fail_mac_after--;
        }
    }
    return fail;
}

static bool fake_mac_read(uint32_t offset, uint32_t *out_val)
{
    bool ok = false;
    if ((out_val != NULL) && (offset < ETH_BSP_FAKE_REGS) && !mac_fail()) {
        *out_val = eth_bsp_fake_regs[offset / 4u];
        if (offset == ETH_DMAMR_OFFSET) {
            eth_bsp_fake_dmamr_read_count++;
        }
        if ((offset == ETH_DMAMR_OFFSET) && (eth_bsp_fake_swr_delay_reads > 0u) &&
            ((eth_bsp_fake_regs[offset / 4u] & (uint32_t)ETH_DMAMR_SWR_Msk) != 0u)) {
            eth_bsp_fake_swr_delay_reads--;
        } else if ((offset == ETH_DMAMR_OFFSET) && !eth_bsp_fake_swr_stuck) {
            /* Hardware clears SWR when the reset completes (RM0468 Rev 3 ETH_DMAMR). */
            eth_bsp_fake_regs[offset / 4u] &= ~(uint32_t)ETH_DMAMR_SWR_Msk;
        }
        ok = true;
    }
    return ok;
}

static bool fake_mac_write(uint32_t offset, uint32_t val)
{
    bool ok = false;
    if ((offset < ETH_BSP_FAKE_REGS) && !mac_fail()) {
        eth_bsp_fake_regs[offset / 4u] = val;
        ok = true;
    }
    return ok;
}

static bool ring_ok(uint32_t ring, uint32_t index, uint32_t limit)
{
    return ((ring == ETH_BSP_RING_RX) || (ring == ETH_BSP_RING_TX)) && (index < limit);
}

static uint32_t ring_count(uint32_t ring)
{
    return (ring == ETH_BSP_RING_RX) ? 8u : 4u;
}

static bool fake_desc_write(uint32_t ring, uint32_t index, uint32_t word, uint32_t value)
{
    bool ok = false;
    if (ring_ok(ring, index, ring_count(ring)) && (word < 4u) && !mac_fail()) {
        if (ring == ETH_BSP_RING_RX) {
            eth_bsp_fake_rx_desc[index][word] = value;
        } else {
            eth_bsp_fake_tx_desc[index][word] = value;
        }
        ok = true;
    }
    return ok;
}

static bool fake_desc_read(uint32_t ring, uint32_t index, uint32_t word, uint32_t *out_value)
{
    bool ok = false;
    if ((out_value != NULL) && ring_ok(ring, index, ring_count(ring)) && (word < 4u) && !mac_fail()) {
        *out_value = (ring == ETH_BSP_RING_RX) ? eth_bsp_fake_rx_desc[index][word]
                                               : eth_bsp_fake_tx_desc[index][word];
        ok = true;
    }
    return ok;
}

/* Layout model: RX descriptors at 0x30000000, TX descriptors after them,
 * RX buffers after TX descriptors, TX buffers after RX buffers. 16 B descriptors. */
static bool fake_desc_addr(uint32_t ring, uint32_t index, uint32_t *out_addr)
{
    bool ok = false;
    if ((out_addr != NULL) && ring_ok(ring, index, ring_count(ring) + 1u)) {
        uint32_t base = (ring == ETH_BSP_RING_RX) ? 0x30000000u : 0x30000080u;
        *out_addr = base + (index * 16u);
        if (((ring == ETH_BSP_RING_RX) && (eth_bsp_fake_desc_align_ring == 1u)) ||
            ((ring == ETH_BSP_RING_TX) && (eth_bsp_fake_desc_align_ring == 2u))) {
            *out_addr += 2u;
        }
        if (eth_bsp_fake_fail_rx_base && (ring == ETH_BSP_RING_RX) && (index == 0u)) {
            ok = false;
        } else if (eth_bsp_fake_fail_tx_base && (ring == ETH_BSP_RING_TX)) {
            ok = false;
        } else if (eth_bsp_fake_fail_tail && (ring == ETH_BSP_RING_RX) && (index == 8u)) {
            ok = false;
        } else {
            ok = true;
        }
    }
    return ok;
}

static bool fake_buf_addr(uint32_t ring, uint32_t index, uint32_t *out_addr)
{
    bool ok = false;
    if ((out_addr != NULL) && ring_ok(ring, index, ring_count(ring))) {
        uint32_t base = (ring == ETH_BSP_RING_RX) ? 0x300000C0u : 0x300030C0u;
        *out_addr = base + (index * 1536u) + eth_bsp_fake_bad_align +
                   ((ring == ETH_BSP_RING_TX) ? eth_bsp_fake_tx_buf_align : 0u);
        ok = !eth_bsp_fake_fail_buf[ring];
    }
    return ok;
}

static bool fake_int_take(void)
{
    bool f = eth_bsp_fake_int_flag;
    eth_bsp_fake_int_flag = false;
    return f;
}

static void fake_assert(void)
{
    eth_bsp_fake_assert_count++;
    eth_bsp_fake_rst_released = false;
}

static void fake_release(void)
{
    eth_bsp_fake_release_count++;
    eth_bsp_fake_rst_released = true;
}

static bool fake_is_released(void)
{
    return eth_bsp_fake_rst_released;
}

/* MDIO and tick are supplied by the test's PHY model through these setters. */
static bool (*s_mdio_read)(uint8_t, uint8_t, uint16_t *);
static bool (*s_mdio_write)(uint8_t, uint8_t, uint16_t);
static uint32_t (*s_tick)(void);

void eth_bsp_fake_bind_phy(bool (*rd)(uint8_t, uint8_t, uint16_t *),
                           bool (*wr)(uint8_t, uint8_t, uint16_t),
                           uint32_t (*tick)(void));
void eth_bsp_fake_bind_phy(bool (*rd)(uint8_t, uint8_t, uint16_t *),
                           bool (*wr)(uint8_t, uint8_t, uint16_t),
                           uint32_t (*tick)(void))
{
    s_mdio_read = rd;
    s_mdio_write = wr;
    s_tick = tick;
}

uint32_t eth_bsp_fake_mdio_read_count;
uint32_t eth_bsp_fake_mdio_write_count;
void (*eth_bsp_fake_mdio_read_hook)(void);
uint8_t eth_bsp_fake_mdio_read_hook_reg;

static bool fake_mdio_read(uint8_t a, uint8_t r, uint16_t *v)
{
    bool ok;
    eth_bsp_fake_mdio_read_count++;
    ok = (s_mdio_read != NULL) && s_mdio_read(a, r, v);
    /* WP5-07: fire the one-shot hook while this register read is in progress. */
    if ((eth_bsp_fake_mdio_read_hook != NULL) && (r == eth_bsp_fake_mdio_read_hook_reg)) {
        void (*hook)(void) = eth_bsp_fake_mdio_read_hook;
        eth_bsp_fake_mdio_read_hook = NULL;
        hook();
    }
    return ok;
}

static bool fake_mdio_write(uint8_t a, uint8_t r, uint16_t v)
{
    eth_bsp_fake_mdio_write_count++;
    return (s_mdio_write != NULL) && s_mdio_write(a, r, v);
}

static uint32_t fake_tick(void)
{
    return (s_tick != NULL) ? s_tick() : 0u;
}

static eth_bsp_if_t s_if;

const eth_bsp_if_t *eth_bsp_fake_if(void)
{
    s_if.mdio_read = fake_mdio_read;
    s_if.mdio_write = fake_mdio_write;
    s_if.phy_reset_assert = fake_assert;
    s_if.phy_reset_release = fake_release;
    s_if.phy_reset_is_released = eth_bsp_fake_use_readback ? fake_is_released : NULL;
    s_if.tick_ms = fake_tick;
    s_if.mac_read = fake_mac_read;
    s_if.mac_write = fake_mac_write;
    s_if.dma_desc_write = fake_desc_write;
    s_if.dma_desc_read = fake_desc_read;
    s_if.dma_desc_addr = fake_desc_addr;
    s_if.dma_buf_addr = fake_buf_addr;
    s_if.int_flag_take = fake_int_take;
    return &s_if;
}

void eth_bsp_fake_reset(void)
{
    eth_bsp_fake_mdio_read_count = 0u;
    eth_bsp_fake_mdio_write_count = 0u;
    eth_bsp_fake_mdio_read_hook = NULL;
    eth_bsp_fake_mdio_read_hook_reg = 0u;
    uint32_t i;
    for (i = 0u; i < (ETH_BSP_FAKE_REGS / 4u); i++) {
        eth_bsp_fake_regs[i] = 0u;
    }
    eth_bsp_fake_fail_mac_after = UINT32_MAX;
    eth_bsp_fake_swr_stuck = false;
    eth_bsp_fake_swr_delay_reads = 0u;
    eth_bsp_fake_dmamr_read_count = 0u;
    eth_bsp_fake_int_flag = false;
    eth_bsp_fake_rst_released = false;
    eth_bsp_fake_use_readback = false;
    eth_bsp_fake_release_count = 0u;
    eth_bsp_fake_assert_count = 0u;
    eth_bsp_fake_bad_align = 0u;
    eth_bsp_fake_desc_align_ring = 0u;
    eth_bsp_fake_fail_tail = false;
    eth_bsp_fake_fail_buf[0] = false;
    eth_bsp_fake_fail_buf[1] = false;
    eth_bsp_fake_tx_buf_align = 0u;
    eth_bsp_fake_fail_tx_base = false;
    eth_bsp_fake_fail_rx_base = false;
}
