#include "drv_eth_mac.h"
#include "eth_hw_port.h"

#include <stddef.h>

/* Phase B: descriptor build, ES0491 Rev 9 configuration and bus-error recovery,
 * all through the privileged BSP hooks. The DMA is configured but not started
 * (SR/ST left clear): v1 is link bring-up only and lwIP is not started
 * (architecture v1.5 Section 8). */

_Static_assert(((ETH_MAC_RX_DESC_COUNT + ETH_MAC_TX_DESC_COUNT) * 16u) +
               ((ETH_MAC_RX_DESC_COUNT + ETH_MAC_TX_DESC_COUNT) * ETH_MAC_BUF_SIZE) <=
               ETH_MAC_DMA_REGION_BYTES, "ETH DMA objects must fit SRAM1+SRAM2 32 KB");
_Static_assert((ETH_MAC_BASE_ADDR + ETH_DMAMR_OFFSET) == 0x40029000u, "ETH_DMAMR address");
_Static_assert((ETH_MAC_BASE_ADDR + ETH_MTLTXQOMR_OFFSET) == 0x40028D00u, "ETH_MTLTXQOMR address");
_Static_assert((ETH_MAC_BASE_ADDR + ETH_DMACRXIWTR_OFFSET) == 0x40029134u, "ETH_DMACRXIWTR address");
_Static_assert((ETH_MAC_BASE_ADDR + ETH_DMACSR_OFFSET) == 0x40029160u, "ETH_DMACSR address");
_Static_assert((ETH_MAC_BASE_ADDR + ETH_MACCR_OFFSET) == 0x40028000u, "ETH_MACCR address");
_Static_assert((ETH_MAC_BASE_ADDR + ETH_DMACTXDLAR_OFFSET) == 0x40029114u, "ETH_DMACTXDLAR address");
_Static_assert((ETH_MAC_BASE_ADDR + ETH_DMACRXDLAR_OFFSET) == 0x4002911Cu, "ETH_DMACRXDLAR address");
_Static_assert((ETH_MAC_BASE_ADDR + ETH_DMACRXDTPR_OFFSET) == 0x40029128u, "ETH_DMACRXDTPR address");
_Static_assert((ETH_MAC_BASE_ADDR + ETH_DMACTXRLR_OFFSET) == 0x4002912Cu, "ETH_DMACTXRLR address");
_Static_assert((ETH_MAC_BASE_ADDR + ETH_DMACRXRLR_OFFSET) == 0x40029130u, "ETH_DMACRXRLR address");
_Static_assert((ETH_MAC_BASE_ADDR + ETH_DMACRXCR_OFFSET) == 0x40029108u, "ETH_DMACRXCR address");
_Static_assert((ETH_MAC_RX_DESC_COUNT >= 4u) && (ETH_MAC_TX_DESC_COUNT >= 4u), "ring length >= 4");
_Static_assert((ETH_MAC_DESC_ALIGN == 4u) && (ETH_MAC_BUF_ALIGN == 32u), "alignment discipline");

/* DMA descriptor and buffer storage. Defined here so the WP5-owned linker sections
 * exist for placement in SRAM1+SRAM2 (IR-WP5-02). Only the privileged BSP binding
 * accesses them, through the dma_* hooks (deviation DEV-503, Rule 8.9). */
static eth_mac_desc_t s_rx_desc[ETH_MAC_RX_DESC_COUNT] ETH_DMA_DESC_SECTION;
static eth_mac_desc_t s_tx_desc[ETH_MAC_TX_DESC_COUNT] ETH_DMA_DESC_SECTION;
static uint8_t s_rx_buf[ETH_MAC_RX_DESC_COUNT][ETH_MAC_BUF_SIZE] ETH_DMA_BUF_SECTION;
static uint8_t s_tx_buf[ETH_MAC_TX_DESC_COUNT][ETH_MAC_BUF_SIZE] ETH_DMA_BUF_SECTION;

static bool mac_bsp_valid(const eth_bsp_if_t *bsp)
{
    bool ok = false;
    if (bsp != NULL) {
        ok = (bsp->mac_read != NULL) && (bsp->mac_write != NULL) &&
             (bsp->dma_desc_write != NULL) && (bsp->dma_desc_read != NULL) &&
             (bsp->dma_desc_addr != NULL) && (bsp->dma_buf_addr != NULL);
    }
    return ok;
}

/* Build both rings through the privileged DMA-memory hook.
 * RX: RDES0 = buffer address, RDES3 = OWN | BUF1V (RM0468 Rev 3 Section 63.10).
 * TX: buffer address only, OWN clear (nothing is transmitted in v1). */
static bool eth_mac_build_descriptors(const eth_bsp_if_t *bsp)
{
    uint32_t i;
    bool ok = true;
    for (i = 0u; (i < ETH_MAC_RX_DESC_COUNT) && ok; i++) {
        uint32_t addr = 0u;
        ok = bsp->dma_buf_addr(ETH_BSP_RING_RX, i, &addr);
        ok = ok && ((addr & (ETH_MAC_BUF_ALIGN - 1u)) == 0u);
        ok = ok && bsp->dma_desc_write(ETH_BSP_RING_RX, i, 0u, addr);
        ok = ok && bsp->dma_desc_write(ETH_BSP_RING_RX, i, 1u, 0u);
        ok = ok && bsp->dma_desc_write(ETH_BSP_RING_RX, i, 2u, 0u);
        ok = ok && bsp->dma_desc_write(ETH_BSP_RING_RX, i, 3u,
                                       ETH_MAC_RDES3_OWN_Msk | ETH_MAC_RDES3_BUF1V_Msk);
    }
    for (i = 0u; (i < ETH_MAC_TX_DESC_COUNT) && ok; i++) {
        uint32_t addr = 0u;
        ok = bsp->dma_buf_addr(ETH_BSP_RING_TX, i, &addr);
        ok = ok && ((addr & (ETH_MAC_BUF_ALIGN - 1u)) == 0u);
        ok = ok && bsp->dma_desc_write(ETH_BSP_RING_TX, i, 0u, addr);
        ok = ok && bsp->dma_desc_write(ETH_BSP_RING_TX, i, 1u, 0u);
        ok = ok && bsp->dma_desc_write(ETH_BSP_RING_TX, i, 2u, 0u);
        ok = ok && bsp->dma_desc_write(ETH_BSP_RING_TX, i, 3u, 0u);
    }
    return ok;
}

static bool mac_soft_reset(const eth_bsp_if_t *bsp)
{
    uint32_t polls;
    uint32_t v = 0u;
    bool done = false;
    bool ok = bsp->mac_write(ETH_DMAMR_OFFSET, ETH_DMAMR_SWR_Msk);
    for (polls = 0u; ok && (polls < ETH_MAC_SWR_POLL_LIMIT) && !done; polls++) {
        ok = bsp->mac_read(ETH_DMAMR_OFFSET, &v);
        done = ok && ((v & ETH_DMAMR_SWR_Msk) == 0u);
    }
    return ok && done;
}

static bool mac_program(const eth_bsp_if_t *bsp)
{
    uint32_t rx_base = 0u;
    uint32_t tx_base = 0u;
    uint32_t rx_tail = 0u;
    uint32_t v = 0u;
    bool ok;

    ok = bsp->dma_desc_addr(ETH_BSP_RING_RX, 0u, &rx_base);
    ok = ok && bsp->dma_desc_addr(ETH_BSP_RING_TX, 0u, &tx_base);
    /* Tail pointer one past the last RX descriptor hands the whole ring to the DMA
     * (RM0468 Rev 3 ETH_DMACRXDTPR: descriptors between head and tail). */
    ok = ok && bsp->dma_desc_addr(ETH_BSP_RING_RX, ETH_MAC_RX_DESC_COUNT, &rx_tail);
    ok = ok && ((rx_base & (ETH_MAC_DESC_ALIGN - 1u)) == 0u) &&
         ((tx_base & (ETH_MAC_DESC_ALIGN - 1u)) == 0u);

    /* ES0491 Rev 9 2.24.4: fixed priority, DA set, TXPR clear (Rx over Tx). */
    ok = ok && bsp->mac_write(ETH_DMAMR_OFFSET, eth_mac_dmamr_value());
    /* ES0491 Rev 9 2.24.4: Tx store-and-forward. TXQEN = 10 enables queue 0. */
    ok = ok && bsp->mac_write(ETH_MTLTXQOMR_OFFSET, ETH_MTLTXQOMR_TSF_Msk | ETH_MTLTXQOMR_TXQEN_EN);
    ok = ok && bsp->mac_write(ETH_DMACRXCR_OFFSET, ETH_DMACRXCR_RBSZ_1536);
    ok = ok && bsp->mac_write(ETH_DMACTXRLR_OFFSET, ETH_MAC_TX_DESC_COUNT - 1u);
    ok = ok && bsp->mac_write(ETH_DMACRXRLR_OFFSET, ETH_MAC_RX_DESC_COUNT - 1u);
    ok = ok && bsp->mac_write(ETH_DMACTXDLAR_OFFSET, tx_base);
    ok = ok && bsp->mac_write(ETH_DMACRXDLAR_OFFSET, rx_base);
    ok = ok && bsp->mac_write(ETH_DMACRXDTPR_OFFSET, rx_tail);

    /* ES0491 Rev 9 2.24.8: never leave RWTU non-zero while RWT is zero. */
    ok = ok && bsp->mac_read(ETH_DMACRXIWTR_OFFSET, &v);
    if (ok && !eth_mac_rxiwtr_is_legal(v)) {
        ok = bsp->mac_write(ETH_DMACRXIWTR_OFFSET, 0u);
    }

    /* ES0491 Rev 9 2.24.11: keep ARP offload disabled. */
    ok = ok && bsp->mac_read(ETH_MACCR_OFFSET, &v);
    ok = ok && bsp->mac_write(ETH_MACCR_OFFSET, v & ~(uint32_t)ETH_MACCR_ARPEN_Msk);
    return ok;
}

eth_if_status_t eth_mac_init(eth_mac_t *mac, const eth_bsp_if_t *bsp)
{
    eth_if_status_t st = ETH_IF_ERR_PARAM;
    if ((mac != NULL) && mac_bsp_valid(bsp)) {
        mac->bsp = bsp;
        mac->bus_error_count = 0u;
        mac->initialised = true;
        mac->configured = false;
        st = ETH_IF_OK;
    } else if (mac != NULL) {
        mac->initialised = false;
    } else {
        /* NULL mac: PARAM already set. */
    }
    return st;
}

eth_if_status_t eth_mac_configure(eth_mac_t *mac)
{
    eth_if_status_t st;
    if (mac == NULL) {
        st = ETH_IF_ERR_PARAM;
    } else if (!mac->initialised) {
        st = ETH_IF_ERR_NOT_INIT;
    } else if (mac_soft_reset(mac->bsp) && eth_mac_build_descriptors(mac->bsp) && mac_program(mac->bsp)) {
        mac->configured = true;
        st = ETH_IF_OK;
    } else {
        mac->configured = false;
        st = ETH_IF_ERR_BUS_ERROR;
    }
    return st;
}

eth_if_status_t eth_mac_on_bus_error(eth_mac_t *mac)
{
    eth_if_status_t st;
    if (mac == NULL) {
        st = ETH_IF_ERR_PARAM;
    } else if (!mac->initialised) {
        st = ETH_IF_ERR_NOT_INIT;
    } else {
        /* ES0491 Rev 9 2.24.2: soft reset, reconfigure, re-create descriptors. */
        mac->configured = false;
        if (mac->bus_error_count < UINT32_MAX) {
            mac->bus_error_count++;
        }
        if (mac_soft_reset(mac->bsp) && eth_mac_build_descriptors(mac->bsp) && mac_program(mac->bsp)) {
            mac->configured = true;
            st = ETH_IF_OK;
        } else {
            st = ETH_IF_ERR_BUS_ERROR;
        }
    }
    return st;
}

eth_if_status_t eth_mac_poll_bus_error(eth_mac_t *mac, bool *out_recovered)
{
    eth_if_status_t st;
    uint32_t sr = 0u;
    if ((mac == NULL) || (out_recovered == NULL)) {
        st = ETH_IF_ERR_PARAM;
    } else if (!mac->initialised) {
        st = ETH_IF_ERR_NOT_INIT;
    } else if (mac->configured && !mac->bsp->mac_read(ETH_DMACSR_OFFSET, &sr)) {
        st = ETH_IF_ERR_BUS_ERROR;
    } else if (mac->configured && ((sr & ETH_DMACSR_FBE_Msk) != 0u)) {
        st = eth_mac_on_bus_error(mac);
        *out_recovered = (st == ETH_IF_OK);
    } else {
        *out_recovered = false;
        st = ETH_IF_OK;
    }
    return st;
}

uint32_t eth_mac_dmamr_value(void)
{
    /* ES0491 Rev 9 2.24.4: fixed priority, DA set, TXPR clear (Rx over Tx). */
    return ETH_DMAMR_DA_Msk;
}

bool eth_mac_rxiwtr_is_legal(uint32_t rxiwtr)
{
    /* ES0491 Rev 9 2.24.8: RWTU non-zero while RWT zero is forbidden. */
    bool rwt_zero = (rxiwtr & ETH_DMACRXIWTR_RWT_Msk) == 0u;
    bool rwtu_set = (rxiwtr & ETH_DMACRXIWTR_RWTU_Msk) != 0u;
    return !(rwt_zero && rwtu_set);
}

/* Placement anchor for the privileged binding; returning the address does not access the memory. */
const void *eth_mac_rx_desc_storage(void);
const void *eth_mac_rx_desc_storage(void)
{
    return &s_rx_desc[0];
}

/* Placement anchor for the privileged binding; returning the address does not access the memory. */
const void *eth_mac_tx_desc_storage(void);
const void *eth_mac_tx_desc_storage(void)
{
    return &s_tx_desc[0];
}

/* Placement anchor for the privileged binding; returning the address does not access the memory. */
const void *eth_mac_rx_buf_storage(void);
const void *eth_mac_rx_buf_storage(void)
{
    return &s_rx_buf[0][0];
}

/* Placement anchor for the privileged binding; returning the address does not access the memory. */
const void *eth_mac_tx_buf_storage(void);
const void *eth_mac_tx_buf_storage(void)
{
    return &s_tx_buf[0][0];
}

uint32_t eth_mac_bus_error_count(const eth_mac_t *mac)
{
    uint32_t n = 0u;
    if (mac != NULL) {
        n = mac->bus_error_count;
    }
    return n;
}
