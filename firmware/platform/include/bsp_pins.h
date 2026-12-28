#ifndef KDI1_BSP_PINS_H
#define KDI1_BSP_PINS_H

#include <stdbool.h>
#include <stdint.h>
#include "bsp_config.h"

/*
 * KDI-1 WP1 Platform GPIO Safe-State Init & ED-11 Coordinated GPIOD_LCKR
 *
 * Citations:
 *   - RM0468 Rev 3 Table 7 (p.134): GPIOA..GPIOE base addresses 0x58020000..0x58021000,
 *     RCC base 0x58024400, RCC_AHB4ENR offset 0x0E0 (Table 65, Section 8.7.42).
 *   - RM0468 Rev 3 Section 11.4 (p.511-521): GPIOx register offsets, reset values,
 *     and Section 11.4.8 LOCK key write sequence (WR LCKK=1, WR LCKK=0, WR LCKK=1, RD, RD).
 *   - pinmap.md Section 1 & Sections 3.4, 3.5, 3.8: rev C pin assignments & safe states;
 *     rev D additions PD5 (OV_FAULT_MCU, EXTI5) and PA6 (LV_OUT_SENSE, ADC12_INP3).
 *   - KDI-1 rev D schematic (hardware lead): PB0 (ETH_PHY_RST_N) has external R22 10 kOhm
 *     pull-up to VDDMAC_PHY (+3V3 via FB3) -> configured OPEN-DRAIN, driven LOW at boot.
 *   - Architecture v1.5 Section 11.2 & WP2 ED-11 (binding): all GPIOD configuration writes
 *     execute pre-scheduler with PRIMASK set, followed by ONE coordinated GPIOD_LCKR sequence.
 */

/* GPIO port & RCC AHB4ENR addresses (RM0468 Rev 3 Table 7 & Section 8.7.42) */
#define BSP_GPIOA_BASE_ADDR       (0x58020000u)
#define BSP_GPIOB_BASE_ADDR       (0x58020400u)
#define BSP_GPIOC_BASE_ADDR       (0x58020800u)
#define BSP_GPIOD_BASE_ADDR       (0x58020C00u)
#define BSP_GPIOE_BASE_ADDR       (0x58021000u)
#define BSP_RCC_AHB4ENR_ADDR      (0x58024400u + 0x0E0u) /* RM0468 Table 65 Section 8.7.42 */

/* GPIOx_LCKR bits (RM0468 Rev 3 Section 11.4.8) */
#define BSP_GPIO_LCKR_LCKK_Msk    (0x00010000u) /* Bit 16 */
#define BSP_GPIO_LCKR_ALL_PINS    (0x0000FFFFu)

/* Key safety & transceiver pins on GPIOD (pinmap.md Sections 3.4, 3.8) */
#define BSP_PIN_CAN_STB_BSRR_SET  (0x00000004u) /* PD2 SET  (bit 2):  CAN transceiver STANDBY */
#define BSP_PIN_LV_EN_BSRR_RST    (0x00080000u) /* PD3 RST  (bit 19): LV feed OFF */

/* PB0 (ETH_PHY_RST_N) drive mode: KDI-1 rev D schematic R22 10k pull-up to VDDMAC_PHY */
#define BSP_PB0_PHY_RST_OPEN_DRAIN (1u)

typedef struct {
    volatile uint32_t MODER;   /* 0x00 */
    volatile uint32_t OTYPER;  /* 0x04 */
    volatile uint32_t OSPEEDR; /* 0x08 */
    volatile uint32_t PUPDR;   /* 0x0C */
    volatile uint32_t IDR;     /* 0x10 */
    volatile uint32_t ODR;     /* 0x14 */
    volatile uint32_t BSRR;    /* 0x18 */
    volatile uint32_t LCKR;    /* 0x1C */
    volatile uint32_t AFRL;    /* 0x20 */
    volatile uint32_t AFRH;    /* 0x24 */
} bsp_gpio_regs_t;

typedef struct {
    uint32_t moder;
    uint32_t otyper;
    uint32_t ospeedr; /* Included in RM0468 Section 11.4.8 LCKR coverage (WP1-10) */
    uint32_t pupdr;
    uint32_t afrl;
    uint32_t afrh;
} bsp_gpio_cfg_expect_t;

typedef struct {
    bsp_gpio_regs_t *gpioa;
    bsp_gpio_regs_t *gpiob;
    bsp_gpio_regs_t *gpioc;
    bsp_gpio_regs_t *gpiod;
    bsp_gpio_regs_t *gpioe;
} bsp_gpio_bank_t;

typedef uint32_t (*bsp_irq_save_fn)(void);
typedef void (*bsp_irq_restore_fn)(uint32_t primask);

typedef struct {
    bsp_irq_save_fn    irq_save;
    bsp_irq_restore_fn irq_restore;
} bsp_irq_ops_t;

/* @context Privileged pre-scheduler init with IRQs masked (or host test). Never from ISR. */
bool bsp_gpio_lock_port(bsp_gpio_regs_t *gpio, uint32_t pin_mask);

/* @context Privileged pre-scheduler init or host test. Pure read-back check. */
bool bsp_gpio_verify_cfg_regs(const bsp_gpio_regs_t *gpio, const bsp_gpio_cfg_expect_t *exp);

/* @context Privileged pre-scheduler init with IRQs masked (or host test). Never from ISR. */
bool bsp_pins_init_regs(const bsp_gpio_bank_t *bank, const bsp_irq_ops_t *irq_ops);

/* @context Privileged SVC 0xCA handler only. GPIO_SM_0 read-back of PD3 (LV_EN):
 * true when MODER3 == 01, OT3 == 0, PUPDR3 == 00 and ODR3 == expected_on.
 * NULL gpiod: target reads the fixed GPIOD base; host returns false. */
bool bsp_pins_lv_output_verify_regs(const bsp_gpio_regs_t *gpiod, bool expected_on);

#if defined(PLATFORM_TARGET_STM32H7)
/* @context Privileged pre-scheduler Reset_Handler only, IRQs masked. */
bool bsp_pins_init(void);
#endif


#if (defined(KDI1_TEST_HOOKS) || defined(KDI1_PLATFORM_TEST_HOOKS)) && defined(BUILD_PROFILE_RELEASE)
#error "WP1-P2-06: Test hook defines (KDI1_TEST_HOOKS / KDI1_PLATFORM_TEST_HOOKS) are forbidden in RELEASE builds"
#endif

#endif /* KDI1_BSP_PINS_H */
