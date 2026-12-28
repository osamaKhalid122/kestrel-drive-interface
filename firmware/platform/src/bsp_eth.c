#include "bsp_eth.h"
#include "bsp_svc.h"
#include "bsp_config.h"
#include "bsp_barrier.h"
#include "osal.h"
#include <stddef.h>

#if defined(BUILD_PROFILE_RELEASE) && (defined(KDI1_TEST_HOOKS) || defined(KDI1_PLATFORM_TEST_HOOKS))
#error "Test hooks MUST NOT be enabled in BUILD_PROFILE_RELEASE (WP1-P2-06)"
#endif

/* IR-WP5-02: ETH DMA descriptors & buffers in SRAM1/2 (MPU R6: 32 KB NC Shareable XN) */
#if defined(PLATFORM_TARGET_STM32H7)
#define KDI1_ETH_DMA_DESC_SEC __attribute__((section(".eth_dma_desc"), aligned(32)))
#define KDI1_ETH_DMA_BUF_SEC  __attribute__((section(".eth_dma_buf"), aligned(32)))
#else
#define KDI1_ETH_DMA_DESC_SEC
#define KDI1_ETH_DMA_BUF_SEC
#endif

#define BSP_PIN_PB0_BSRR_SET (0x00000001u) /* PB0 high-Z (open-drain released via R22 10k) */
#define BSP_PIN_PB0_BSRR_RST (0x00010000u) /* PB0 driven LOW (PHY held in reset) */
#define BSP_PIN_PB0_IDR_Msk  (0x00000001u) /* PB0 input state */

static uint32_t s_rx_desc[BSP_ETH_DESC_COUNT][BSP_ETH_DESC_WORDS] KDI1_ETH_DMA_DESC_SEC;
static uint32_t s_tx_desc[BSP_ETH_DESC_COUNT][BSP_ETH_DESC_WORDS] KDI1_ETH_DMA_DESC_SEC;
static uint8_t  s_rx_buf[BSP_ETH_DESC_COUNT][BSP_ETH_BUF_SIZE_BYTES] KDI1_ETH_DMA_BUF_SEC;
static uint8_t  s_tx_buf[BSP_ETH_DESC_COUNT][BSP_ETH_BUF_SIZE_BYTES] KDI1_ETH_DMA_BUF_SEC;
/* IR-WP5-02: Verify DMA descriptors + buffers fit within 32 KB SRAM1/2 MPU R6 */
_Static_assert((sizeof(s_rx_desc) + sizeof(s_tx_desc) + sizeof(s_rx_buf) + sizeof(s_tx_buf)) <= 32768u,
               "ETH DMA descriptors and buffers must fit inside 32 KB SRAM1+SRAM2 MPU R6");
_Static_assert((sizeof(s_rx_desc[0]) % 4u) == 0u, "ETH RX descriptor 4-byte aligned");
_Static_assert((BSP_ETH_BUF_SIZE_BYTES % 32u) == 0u, "ETH buffer size 32-byte aligned");
/* WP5-04 / Lead ruling: compile-time proof that ETH_MACMDIOAR CR[3:0] keeps MDC in 1.0..2.5 MHz */
_Static_assert(BSP_ETH_HCLK_HZ == 200000000u,
               "KDI-1 eth_hclk must equal 200 MHz (HSE 25 MHz, PLL1 400 MHz, HPRE /2)");
_Static_assert((BSP_ETH_HCLK_HZ >= 150000000u) && (BSP_ETH_HCLK_HZ <= 250000000u),
               "eth_hclk must lie inside RM0468 Rev 3 Table 571 CR=0100 range 150-250 MHz");
_Static_assert((BSP_ETH_MDIOAR_CR_200MHZ & BSP_ETH_MDIOAR_CR_Msk) == (BSP_ETH_MDIOAR_CR_VAL * 256u),
               "ETH_MACMDIOAR CR[3:0] must encode 0b0100 (CSR/102)");
_Static_assert(BSP_ETH_MDIOAR_CR_Pos == 8u,
               "ETH_MACMDIOAR CR[3:0] starts at bit 8 (RM0468 Rev 3 Sec 63.11.4 p.3039)");
_Static_assert((BSP_ETH_MDC_HZ >= (ETH_BSP_MDC_MIN_KHZ * 1000u)) && (BSP_ETH_MDC_HZ <= BSP_ETH_MDC_MAX_HZ),
               "Resulting ETH MDC frequency must be within 1.0-2.5 MHz");
_Static_assert(BSP_ETH_MDIO_POLL_LIMIT > 0u,
               "ETH MDIO busy-wait poll limit must be non-zero");

static volatile uint32_t *s_mac_regs      = NULL;
static uint32_t           s_mac_reg_words = 0u;
static bsp_gpio_regs_t   *s_gpiob         = NULL;
static volatile uint32_t  s_exti1_flag    = 0u;
static volatile uint32_t  s_eth_irq_flag  = 0u;

KDI1_PRIV_FUNC bool bsp_eth_clocks_and_rmii_init_regs(volatile uint32_t *rcc_apb4enr,
                                                      volatile uint32_t *syscfg_pmcr,
                                                      volatile uint32_t *rcc_ahb1enr)
{
    bool ok = false;

    if ((rcc_apb4enr != NULL) && (syscfg_pmcr != NULL) && (rcc_ahb1enr != NULL)) {
        /* 1. Enable SYSCFG clock (RM0468 Rev 3 Sec 8.7.47 Table 70 p.450, bit 1) */
        *rcc_apb4enr |= BSP_RCC_APB4ENR_SYSCFGEN;
        /* 2. Ensure ETH clocks are OFF before changing EPIS (IR-WP5-05) */
        *rcc_ahb1enr &= ~BSP_RCC_AHB1ENR_ETH_Msk;
        /* 3. Program SYSCFG_PMCR EPIS[2:0] = 0b100 (RMII, RM0468 Rev 3 Sec 12.4.1 p.528) */
        uint32_t pmcr = (*syscfg_pmcr & ~BSP_SYSCFG_PMCR_EPIS_Msk) | BSP_SYSCFG_PMCR_EPIS_RMII;
        *syscfg_pmcr = pmcr;
        /* 4. Enable ETH1MACEN | ETH1TXEN | ETH1RXEN (RM0468 Rev 3 Sec 8.7.40 p.434) */
        *rcc_ahb1enr |= BSP_RCC_AHB1ENR_ETH_Msk;
        ok = true;
    }
    return ok;
}

KDI1_PRIV_FUNC void bsp_eth_bind_hw(volatile uint32_t *mac_regs,
                                    uint32_t mac_reg_words,
                                    bsp_gpio_regs_t *gpiob)
{
    s_mac_regs      = mac_regs;
    s_mac_reg_words = mac_reg_words;
    s_gpiob         = gpiob;
    s_exti1_flag    = 0u;
    s_eth_irq_flag  = 0u;
}

KDI1_PRIV_FUNC void bsp_eth_isr_handler(void)
{
    /* WP1-P2-05: release store + DMB (same atomic pattern as WP5 DEV-505) */
    bsp_dmb();
    __atomic_store_n(&s_eth_irq_flag, 1u, __ATOMIC_RELEASE);
}

KDI1_PRIV_FUNC void bsp_eth_exti1_isr_handler(void)
{
    /* WP1-P2-05: release store + DMB */
    bsp_dmb();
    __atomic_store_n(&s_exti1_flag, 1u, __ATOMIC_RELEASE);
}

bool bsp_eth_mac_flag_take(void)
{
    /* WP1-P2-05: atomic exchange + DMB eliminates read-then-clear ISR race */
    uint32_t prev = __atomic_exchange_n(&s_eth_irq_flag, 0u, __ATOMIC_ACQ_REL);
    bsp_dmb();
    return (prev != 0u);
}

static bool eth_mac_offset_valid(uint32_t offset)
{
    return ((offset & 0x3u) == 0u) &&
           (offset < BSP_ETH_MAC_REG_WINDOW_SIZE) &&
           ((offset >> 2u) < s_mac_reg_words) &&
           (s_mac_regs != NULL);
}

#if defined(KDI1_PLATFORM_TEST_HOOKS)
static uint32_t s_mdio_idle_after = 0u;
void bsp_eth_test_set_mdio_idle_after(uint32_t polls);
void bsp_eth_test_set_mdio_idle_after(uint32_t polls)
{
    s_mdio_idle_after = polls;
}
#endif

static bool wait_mdio_idle(void)
{
    uint32_t idx = BSP_ETH_MACMDIOAR_OFFSET >> 2u;
    bool idle = false;

    for (uint32_t i = 0u; (i < BSP_ETH_MDIO_POLL_LIMIT) && (!idle); i++) {
#if defined(KDI1_PLATFORM_TEST_HOOKS)
        if (s_mdio_idle_after > 0u) {
            if (i >= s_mdio_idle_after) {
                idle = true;
            }
            continue;
        }
#endif
        if ((s_mac_regs[idx] & BSP_ETH_MDIOAR_MB_Msk) == 0u) {
            idle = true;
        }
    }
    return idle;
}

static bool hook_mdio_read(uint8_t phy_addr, uint8_t reg, uint16_t *out_val)
{
    bool ok = false;

    if ((bsp_svc_authorize_eth((uint32_t)BSP_SVC_ID_ETH_MDIO_READ) == BSP_SVC_OK) &&
        (phy_addr <= 31u) && (reg <= 31u) && (out_val != NULL) &&
        eth_mac_offset_valid(BSP_ETH_MACMDIODR_OFFSET)) {
        if (wait_mdio_idle()) {
            uint32_t ar = (((uint32_t)phy_addr << 21u) | ((uint32_t)reg << 16u) |
                           BSP_ETH_MDIOAR_CR_200MHZ | BSP_ETH_MDIOAR_GOC_READ |
                           BSP_ETH_MDIOAR_MB_Msk);
            s_mac_regs[BSP_ETH_MACMDIOAR_OFFSET >> 2u] = ar;
#if !defined(PLATFORM_TARGET_STM32H7)
            /* Host simulation: clear MB unless bit 31 forces a completion timeout */
            if ((s_mac_regs[0] & 0x80000000u) == 0u) {
                s_mac_regs[BSP_ETH_MACMDIOAR_OFFSET >> 2u] &= ~BSP_ETH_MDIOAR_MB_Msk;
            }
#endif
            if (wait_mdio_idle()) {
                *out_val = (uint16_t)(s_mac_regs[BSP_ETH_MACMDIODR_OFFSET >> 2u] & 0xFFFFu);
                ok = true;
            }
        }
    }
    return ok;
}

static bool hook_mdio_write(uint8_t phy_addr, uint8_t reg, uint16_t val)
{
    bool ok = false;

    if ((bsp_svc_authorize_eth((uint32_t)BSP_SVC_ID_ETH_MDIO_WRITE) == BSP_SVC_OK) &&
        (phy_addr <= 31u) && (reg <= 31u) &&
        eth_mac_offset_valid(BSP_ETH_MACMDIODR_OFFSET)) {
        if (wait_mdio_idle()) {
            s_mac_regs[BSP_ETH_MACMDIODR_OFFSET >> 2u] = (uint32_t)val;
            uint32_t ar = (((uint32_t)phy_addr << 21u) | ((uint32_t)reg << 16u) |
                           BSP_ETH_MDIOAR_CR_200MHZ | BSP_ETH_MDIOAR_GOC_WRITE |
                           BSP_ETH_MDIOAR_MB_Msk);
            s_mac_regs[BSP_ETH_MACMDIOAR_OFFSET >> 2u] = ar;
#if !defined(PLATFORM_TARGET_STM32H7)
            if ((s_mac_regs[0] & 0x80000000u) == 0u) {
                s_mac_regs[BSP_ETH_MACMDIOAR_OFFSET >> 2u] &= ~BSP_ETH_MDIOAR_MB_Msk;
            }
#endif
            ok = wait_mdio_idle();
        }
    }
    return ok;
}

static void hook_phy_reset_assert(void)
{
    if ((bsp_svc_authorize_eth((uint32_t)BSP_SVC_ID_ETH_PHY_RST_ASSERT) == BSP_SVC_OK) &&
        (s_gpiob != NULL)) {
        s_gpiob->BSRR = BSP_PIN_PB0_BSRR_RST;
#if !defined(PLATFORM_TARGET_STM32H7)
        s_gpiob->IDR &= ~BSP_PIN_PB0_IDR_Msk;
#endif
    }
}

static void hook_phy_reset_release(void)
{
    if ((bsp_svc_authorize_eth((uint32_t)BSP_SVC_ID_ETH_PHY_RST_RELEASE) == BSP_SVC_OK) &&
        (s_gpiob != NULL)) {
        s_gpiob->BSRR = BSP_PIN_PB0_BSRR_SET;
#if !defined(PLATFORM_TARGET_STM32H7)
        s_gpiob->IDR |= BSP_PIN_PB0_IDR_Msk;
#endif
    }
}

static bool hook_phy_reset_is_released(void)
{
    bool rel = false;

    if ((bsp_svc_authorize_eth((uint32_t)BSP_SVC_ID_ETH_PHY_RST_IS_REL) == BSP_SVC_OK) &&
        (s_gpiob != NULL)) {
        rel = ((s_gpiob->IDR & BSP_PIN_PB0_IDR_Msk) != 0u);
    }
    return rel;
}

static uint32_t hook_tick_ms(void)
{
    return osal_tick_ms();
}

static bool hook_mac_read(uint32_t offset, uint32_t *out_val)
{
    bool ok = false;

    if ((bsp_svc_authorize_eth((uint32_t)BSP_SVC_ID_ETH_MAC_READ) == BSP_SVC_OK) &&
        (out_val != NULL) && eth_mac_offset_valid(offset)) {
        *out_val = s_mac_regs[offset >> 2u];
        ok = true;
    }
    return ok;
}

static bool hook_mac_write(uint32_t offset, uint32_t val)
{
    bool ok = false;

    if ((bsp_svc_authorize_eth((uint32_t)BSP_SVC_ID_ETH_MAC_WRITE) == BSP_SVC_OK) &&
        eth_mac_offset_valid(offset)) {
        s_mac_regs[offset >> 2u] = val;
        ok = true;
    }
    return ok;
}

static bool hook_dma_desc_write(uint32_t ring, uint32_t index, uint32_t word, uint32_t value)
{
    bool ok = false;

    if ((bsp_svc_authorize_eth((uint32_t)BSP_SVC_ID_ETH_DMA_DESC_WRITE) == BSP_SVC_OK) &&
        (ring <= ETH_BSP_RING_TX) && (index < BSP_ETH_DESC_COUNT) && (word < BSP_ETH_DESC_WORDS)) {
        if (ring == ETH_BSP_RING_RX) {
            s_rx_desc[index][word] = value;
        } else {
            s_tx_desc[index][word] = value;
        }
        ok = true;
    }
    return ok;
}

static bool hook_dma_desc_read(uint32_t ring, uint32_t index, uint32_t word, uint32_t *out_value)
{
    bool ok = false;

    if ((bsp_svc_authorize_eth((uint32_t)BSP_SVC_ID_ETH_DMA_DESC_READ) == BSP_SVC_OK) &&
        (out_value != NULL) && (ring <= ETH_BSP_RING_TX) &&
        (index < BSP_ETH_DESC_COUNT) && (word < BSP_ETH_DESC_WORDS)) {
        if (ring == ETH_BSP_RING_RX) {
            *out_value = s_rx_desc[index][word];
        } else {
            *out_value = s_tx_desc[index][word];
        }
        ok = true;
    }
    return ok;
}

static bool hook_dma_desc_addr(uint32_t ring, uint32_t index, uint32_t *out_addr)
{
    bool ok = false;

    if ((out_addr != NULL) && (ring <= ETH_BSP_RING_TX) && (index < BSP_ETH_DESC_COUNT)) {
        uint32_t base = (ring == ETH_BSP_RING_RX) ? 0x30000000u : 0x30000040u;
        *out_addr = base + (index * (BSP_ETH_DESC_WORDS * 4u));
        ok = true;
    }
    return ok;
}

static bool hook_dma_buf_addr(uint32_t ring, uint32_t index, uint32_t *out_addr)
{
    bool ok = false;

    if ((out_addr != NULL) && (ring <= ETH_BSP_RING_TX) && (index < BSP_ETH_DESC_COUNT)) {
        uint32_t base = (ring == ETH_BSP_RING_RX) ? 0x30000100u : 0x30001900u;
        *out_addr = base + (index * BSP_ETH_BUF_SIZE_BYTES);
        ok = true;
    }
    return ok;
}

static bool hook_int_flag_take(void)
{
    bool taken = false;

    if (bsp_svc_authorize_eth((uint32_t)BSP_SVC_ID_ETH_INT_FLAG_TAKE) == BSP_SVC_OK) {
        uint32_t prev = __atomic_exchange_n(&s_exti1_flag, 0u, __ATOMIC_ACQ_REL);
        bsp_dmb();
        taken = (prev != 0u);
    }
    return taken;
}

bool bsp_eth_get_if(eth_bsp_if_t *out)
{
    bool ok = false;

    if (out != NULL) {
        (void)s_rx_buf[0][0];
        (void)s_tx_buf[0][0];
        out->mdio_read             = hook_mdio_read;
        out->mdio_write            = hook_mdio_write;
        out->phy_reset_assert      = hook_phy_reset_assert;
        out->phy_reset_release     = hook_phy_reset_release;
        out->phy_reset_is_released = hook_phy_reset_is_released;
        out->tick_ms               = hook_tick_ms;
        out->mac_read              = hook_mac_read;
        out->mac_write             = hook_mac_write;
        out->dma_desc_write        = hook_dma_desc_write;
        out->dma_desc_read         = hook_dma_desc_read;
        out->dma_desc_addr         = hook_dma_desc_addr;
        out->dma_buf_addr          = hook_dma_buf_addr;
        out->int_flag_take         = hook_int_flag_take;
        ok = true;
    }
    return ok;
}
