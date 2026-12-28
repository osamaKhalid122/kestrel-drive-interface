#ifndef KDI1_BSP_ETH_H
#define KDI1_BSP_ETH_H

#include <stdbool.h>
#include <stdint.h>
#include "eth_bsp_if.h"
#include "bsp_clock.h"
#include "bsp_pins.h"

/*
 * KDI-1 WP1 Privileged Ethernet BSP Implementation (IR-WP5-01..05, WP5-04 / KC-18)
 *
 * Implements WP5's eth_bsp_if.h (sha256: 7c1d915766418970483c0a9bf6e5908eb6273a07484328f98e379e890972639d)
 * as privileged SVC-backed BSP code.
 *
 * Citations:
 *   - RM0468 Rev 3 Table 7: SYSCFG base 0x58000400, ETH base 0x40028000..0x400293FF.
 *   - RM0468 Rev 3 Section 12.4.1 p.528: SYSCFG_PMCR offset 0x04, bits 23:21 EPIS[2:0] = 0b100 (RMII).
 *   - RM0468 Rev 3 Section 8.7.47 Table 70 p.450: RCC_APB4ENR offset 0x0F4, bit 1 SYSCFGEN.
 *   - RM0468 Rev 3 Section 8.7.40 Table 63 p.434: RCC_AHB1ENR offset 0x0D8, bits 15..17
 *     ETH1MACEN (bit 15), ETH1TXEN (bit 16), ETH1RXEN (bit 17).
 *   - RM0468 Rev 3 Figure 58 (p.344) & Section 8.7.7 RCC_D1CFGR (p.373): eth_hclk = rcc_hclk1.
 *     KDI-1 clock tree (bsp_clock.c): HSE 25 MHz -> PLL1 (/5 x160 /2) = 400 MHz SYSCLK ->
 *     D1CPRE=/1 (400 MHz CPU) -> HPRE=/2 -> eth_hclk = 200 MHz.
 *   - RM0468 Rev 3 Section 63.6.1 Table 571 (p.2894) & Section 63.11.4 ETH_MACMDIOAR (offset 0x0200,
 *     pp.3038-3039): CR[3:0] (bits 11:8) = 0b0100 for eth_hclk 150-250 MHz -> MDC = eth_hclk / 102.
 *     At eth_hclk = 200 MHz, MDC = 200,000,000 / 102 = 1,960,784 Hz (~1.961 MHz), inside
 *     IEEE 802.3 & Lead bounds [1.0 MHz, 2.5 MHz].
 *   - Note on IR-WP5-05 ordering: RM0468 Rev 3 Sec 12.4.1 (p.528) and Sec 63.6.3 (p.2901) do NOT
 *     explicitly state the EPIS-vs-ETH-clock ordering in prose; WP1 conservatively sets EPIS=RMII
 *     while ETH1MACEN/ETH1TXEN/ETH1RXEN are 0 (clocks off), then enables ETH clocks.
 */

#define BSP_SYSCFG_PMCR_ADDR        (0x58000404u)
#define BSP_SYSCFG_PMCR_EPIS_Msk    (0x00E00000u) /* Bits 23:21 */
#define BSP_SYSCFG_PMCR_EPIS_RMII   (0x00800000u) /* 0b100 << 21 */
#define BSP_RCC_APB4ENR_SYSCFGEN    (0x00000002u) /* Bit 1 */
#define BSP_RCC_AHB1ENR_ETH_Msk     (0x00038000u) /* Bits 17:15 (ETH1RXEN|ETH1TXEN|ETH1MACEN) */

#define BSP_ETH_MAC_BASE_ADDR       (0x40028000u)
#define BSP_ETH_MAC_REG_WINDOW_SIZE (0x00001400u) /* 0x40028000..0x400293FF */
#define BSP_ETH_MACMDIOAR_OFFSET    (0x00000200u)
#define BSP_ETH_MACMDIODR_OFFSET    (0x00000204u)
#define BSP_ETH_MDIOAR_MB_Msk       (0x00000001u) /* Bit 0: MII Busy */
#define BSP_ETH_MDIOAR_GOC_WRITE    (0x00000004u) /* Bits 3:2 = 0b01 */
#define BSP_ETH_MDIOAR_GOC_READ     (0x0000000Cu) /* Bits 3:2 = 0b11 */

/*
 * MDIO clock derivation (RM0468 Rev 3 Sec 63.6.1 Table 571 p.2894 & Sec 63.11.4 pp.3038-3040):
 *   HSE 25 MHz / 5 * 160 / 2 = 400 MHz SYSCLK; D1CPRE=/1; HPRE=/2 -> eth_hclk = 200 MHz.
 *   CR[3:0] = 0b0100 (bits 11:8 = 0x00000400) -> CSR clock / 102 -> MDC = 1,960,784 Hz (~1.961 MHz).
 */
#define BSP_ETH_HCLK_HZ             ((((BSP_CLK_KDI1_HSE_HZ / 5u) * 160u) / 2u) / 2u)
#define BSP_ETH_MDIOAR_CR_Pos       (8u)
#define BSP_ETH_MDIOAR_CR_Msk       (0x00000F00u) /* Bits 11:8 */
#define BSP_ETH_MDIOAR_CR_VAL       (0x00000004u) /* 0b0100: eth_hclk 150-250 MHz, CSR/102 */
#define BSP_ETH_MDIOAR_CR_DIV       (102u)
#define BSP_ETH_MDIOAR_CR_200MHZ    (0x00000400u) /* BSP_ETH_MDIOAR_CR_VAL << 8 */
#define BSP_ETH_MDC_HZ              (BSP_ETH_HCLK_HZ / BSP_ETH_MDIOAR_CR_DIV)
#define BSP_ETH_MDC_MAX_HZ          (2500000u)    /* IEEE 802.3 / RM0468 Sec 63.6.1 p.2894 */

/*
 * Bounded MDIO busy-wait poll limit derived from ETH_BSP_MDIO_OP_TIMEOUT_US (200 us) at
 * f_CPU = 400 MHz (BSP_CLK_VOS1_PLL_MAX_HZ):
 *   200 us * 400 cycles/us / 8 cycles/poll = 10000 iterations.
 * UNVERIFIED: BSP_ETH_MDIO_POLL_CYCLES_EST (8 cycles/poll over AHB1 Device memory at -O2) is
 * an engineering estimate and has NOT been measured on real STM32H723VGT6 silicon.
 */
#define BSP_ETH_MDIO_POLL_CYCLES_EST (8u)
#define BSP_ETH_MDIO_POLL_LIMIT      ((ETH_BSP_MDIO_OP_TIMEOUT_US * (BSP_CLK_VOS1_PLL_MAX_HZ / 1000000u)) / BSP_ETH_MDIO_POLL_CYCLES_EST)

#define BSP_ETH_DESC_COUNT          (4u)
#define BSP_ETH_DESC_WORDS          (4u)
#define BSP_ETH_BUF_SIZE_BYTES      (1536u)

/* IR-WP5-05: Enable SYSCFGEN, set EPIS=RMII while ETH clocks are off, then enable ETH1MAC/TX/RX */
bool bsp_eth_clocks_and_rmii_init_regs(volatile uint32_t *rcc_apb4enr,
                                       volatile uint32_t *syscfg_pmcr,
                                       volatile uint32_t *rcc_ahb1enr);

/* Bind privileged register backing pointers (called during privileged startup / host tests) */
void bsp_eth_bind_hw(volatile uint32_t *mac_regs,
                     uint32_t mac_reg_words,
                     bsp_gpio_regs_t *gpiob);

/* Populate WP5's eth_bsp_if_t hook table with WP1 SVC-backed privileged functions */
bool bsp_eth_get_if(eth_bsp_if_t *out);

/* Privileged ISRs (IR-WP5-01): set flag ONLY; zero MDIO or blocking work in ISR */
void bsp_eth_isr_handler(void);
void bsp_eth_exti1_isr_handler(void);
bool bsp_eth_mac_flag_take(void);

#endif /* KDI1_BSP_ETH_H */
