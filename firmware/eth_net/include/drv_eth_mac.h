/*
 * KDI-1 WP5 Ethernet - ETH MAC/DMA driver public API (Phase B)
 *
 * All register and DMA-memory access goes through the privileged BSP hooks
 * (include/eth_bsp_if.h). eth_net never dereferences ETH registers or SRAM1+SRAM2.
 *
 * Citations:
 *   - Architecture v1.5 Section 7: descriptors 4-byte aligned, buffers 32-byte
 *     aligned; SRAM1+SRAM2 0x30000000, 32 KB, Normal non-cacheable shareable.
 *   - WP5 brief scope 2: 8 RX + 4 TX buffers x 1536 B.
 *   - ES0491 Rev 9: 2.24.2 (soft reset, reconfigure, re-create descriptors on bus
 *     error), 2.24.4 (DA set, TXPR clear, Tx store-and-forward), 2.24.8 (RWTU
 *     non-zero while RWT zero forbidden), 2.24.11 (ARP offload disabled).
 *   - RM0468 Rev 3 Section 63.9.1 DMA initialisation: ring length >= 4, programmed
 *     as count - 1 (Section 63.11 ETH_DMACTXRLR: "If you want to have 10
 *     descriptors, program it to a value of 0x9"); receive descriptors owned by DMA
 *     (bit 31 of RDES3).
 *   - RM0468 Rev 3 Section 63.10 receive normal descriptor read format: RDES0
 *     buffer 1 address, RDES3 OWN bit 31, BUF1V bit 24.
 *   - RM0468 Rev 3 Section 63.11 register map:
 *     ETH_MACCR 0x0000 (ARPEN bit 31); ETH_MTLTXQOMR 0x0D00 (TXQEN bits 3:2,
 *     10 = enabled; TSF bit 1); ETH_DMAMR 0x1000 (SWR bit 0, DA bit 1, TXPR bit 11);
 *     ETH_DMACRXCR 0x1108 (RBSZ bits 14:1); ETH_DMACTXDLAR 0x1114;
 *     ETH_DMACRXDLAR 0x111C; ETH_DMACRXDTPR 0x1128; ETH_DMACTXRLR 0x112C;
 *     ETH_DMACRXRLR 0x1130; ETH_DMACRXIWTR 0x1134 (RWT bits 7:0, RWTU bits 17:16);
 *     ETH_DMACSR 0x1160 (FBE bit 12).
 *   - RM0468 Rev 3 ETH_DMAMR SWR: cleared by hardware when reset completes; read
 *     zero before reprogramming. Completion needs the PHY interface clocks.
 */
#ifndef KDI1_DRV_ETH_MAC_H
#define KDI1_DRV_ETH_MAC_H

#include <stdbool.h>
#include <stdint.h>

#include "eth_if.h"
#include "eth_bsp_if.h"

#define ETH_MAC_RX_DESC_COUNT      (8u)
#define ETH_MAC_TX_DESC_COUNT      (4u)
#define ETH_MAC_BUF_SIZE           (1536u)
#define ETH_MAC_DESC_ALIGN         (4u)
#define ETH_MAC_BUF_ALIGN          (32u)
#define ETH_MAC_DMA_BASE_ADDR      (0x30000000u)
#define ETH_MAC_DMA_REGION_BYTES   (32768u)

#define ETH_MACCR_OFFSET           (0x0000u)
#define ETH_MACCR_ARPEN_Msk        (1uL << 31u)
#define ETH_MTLTXQOMR_OFFSET       (0x0D00u)
#define ETH_MTLTXQOMR_TSF_Msk      (1uL << 1u)
#define ETH_MTLTXQOMR_TXQEN_EN     (0x00000008uL) /* TXQEN bits 3:2 = 10 */
#define ETH_DMAMR_OFFSET           (0x1000u)
#define ETH_DMAMR_SWR_Msk          (1uL << 0u)
#define ETH_DMAMR_DA_Msk           (1uL << 1u)
#define ETH_DMAMR_TXPR_Msk         (1uL << 11u)
#define ETH_DMACRXCR_OFFSET        (0x1108u)
#define ETH_DMACRXCR_RBSZ_1536     (1536uL << 1u) /* RBSZ bits 14:1 */
#define ETH_DMACTXDLAR_OFFSET      (0x1114u)
#define ETH_DMACRXDLAR_OFFSET      (0x111Cu)
#define ETH_DMACRXDTPR_OFFSET      (0x1128u)
#define ETH_DMACTXRLR_OFFSET       (0x112Cu)
#define ETH_DMACRXRLR_OFFSET       (0x1130u)
#define ETH_DMACRXIWTR_OFFSET      (0x1134u)
#define ETH_DMACRXIWTR_RWT_Msk     (0x000000FFuL)
#define ETH_DMACRXIWTR_RWTU_Msk    (0x00030000uL)
#define ETH_DMACSR_OFFSET          (0x1160u)
#define ETH_DMACSR_FBE_Msk         (1uL << 12u)

#define ETH_MAC_RDES3_OWN_Msk      (1uL << 31u)
#define ETH_MAC_RDES3_BUF1V_Msk    (1uL << 24u)

/* Bounded polls of ETH_DMAMR SWR. Iteration bound, not a time; the time per poll
 * depends on the binding. UNVERIFIED against hardware reset duration. */
#define ETH_MAC_SWR_POLL_LIMIT     (10000u)

/* Section placement: WP5-owned names. Platform linker must map them into
 * SRAM1_2 (integration request IR-WP5-02). No-op on host. */
#if defined(ETH_NET_TARGET_STM32H7)
#define ETH_DMA_DESC_SECTION __attribute__((section(".kdi1_eth_dma_desc"), aligned(ETH_MAC_DESC_ALIGN)))
#define ETH_DMA_BUF_SECTION  __attribute__((section(".kdi1_eth_dma_buf"), aligned(ETH_MAC_BUF_ALIGN)))
#else
#define ETH_DMA_DESC_SECTION __attribute__((aligned(ETH_MAC_DESC_ALIGN)))
#define ETH_DMA_BUF_SECTION  __attribute__((aligned(ETH_MAC_BUF_ALIGN)))
#endif

/* Normal DMA descriptor: 4 x 32-bit words (RM0468 Rev 3 Section 63 descriptor format). */
typedef struct {
    volatile uint32_t des0;
    volatile uint32_t des1;
    volatile uint32_t des2;
    volatile uint32_t des3;
} eth_mac_desc_t;

typedef struct {
    const eth_bsp_if_t *bsp;
    uint32_t bus_error_count;
    bool     initialised;
    bool     configured;
} eth_mac_t;

eth_if_status_t eth_mac_init(eth_mac_t *mac, const eth_bsp_if_t *bsp);
eth_if_status_t eth_mac_configure(eth_mac_t *mac);
eth_if_status_t eth_mac_poll_bus_error(eth_mac_t *mac, bool *out_recovered);
eth_if_status_t eth_mac_on_bus_error(eth_mac_t *mac);
uint32_t        eth_mac_dmamr_value(void);
bool            eth_mac_rxiwtr_is_legal(uint32_t rxiwtr);
uint32_t        eth_mac_bus_error_count(const eth_mac_t *mac);

#endif /* KDI1_DRV_ETH_MAC_H */
