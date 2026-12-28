#include "bsp_pins.h"
#include <stddef.h>

/* Helper macros for 2-bit per-pin fields (MODER, OSPEEDR, PUPDR) */
#define GPIO_MODE_INPUT   (0u)
#define GPIO_MODE_OUTPUT  (1u)
#define GPIO_MODE_AF      (2u)
#define GPIO_MODE_ANALOG  (3u)

#define GPIO_SPEED_LOW    (0u)
#define GPIO_SPEED_HIGH   (2u)
#define GPIO_SPEED_VHIGH  (3u)

#define GPIO_PULL_UP      (1u)
#define GPIO_PULL_DOWN    (2u)

#define PIN2(pin, val)    (((uint32_t)(val)) << ((uint32_t)(pin) * 2u))
#define AF_LO(pin, af)    (((uint32_t)(af))  << ((uint32_t)(pin) * 4u))
#define AF_HI(pin, af)    (((uint32_t)(af))  << (((uint32_t)(pin) - 8u) * 4u))

#if defined(KDI1_PLATFORM_TEST_HOOKS)
static uint32_t s_lckr_wr_log[3] = { 0u, 0u, 0u };
static uint32_t s_lckr_wr_count  = 0u;
static bool     s_inject_lckr_fail = false;
static bool     s_inject_cfg_fail  = false;
void bsp_pins_test_set_cfg_fail(bool fail);

void bsp_pins_test_reset_hooks(void);
void bsp_pins_test_set_lckr_fail(bool fail);
uint32_t bsp_pins_test_get_lckr_log(uint32_t idx);
uint32_t bsp_pins_test_get_lckr_count(void);

void bsp_pins_test_reset_hooks(void)
{
    s_lckr_wr_log[0]   = 0u;
    s_lckr_wr_log[1]   = 0u;
    s_lckr_wr_log[2]   = 0u;
    s_lckr_wr_count    = 0u;
    s_inject_lckr_fail = false;
    s_inject_cfg_fail  = false;
}

void bsp_pins_test_set_cfg_fail(bool fail)
{
    s_inject_cfg_fail = fail;
}

void bsp_pins_test_set_lckr_fail(bool fail)
{
    s_inject_lckr_fail = fail;
}

uint32_t bsp_pins_test_get_lckr_log(uint32_t idx)
{
    uint32_t val = 0u;
    if (idx < 3u) {
        val = s_lckr_wr_log[idx];
    }
    return val;
}

uint32_t bsp_pins_test_get_lckr_count(void)
{
    return s_lckr_wr_count;
}
#endif

#if defined(KDI1_PLATFORM_TEST_HOOKS)
static void write_lckr_observed(bsp_gpio_regs_t *gpio, uint32_t val)
{
    gpio->LCKR = val;
    s_lckr_wr_log[s_lckr_wr_count & 3u] = val;
    s_lckr_wr_count++;
}
#define KDI1_WRITE_LCKR(g, v) write_lckr_observed((g), (v))
#else
#define KDI1_WRITE_LCKR(g, v) ((g)->LCKR = (v))
#endif

static void write_port_cfg(bsp_gpio_regs_t *gpio,
                           uint32_t bsrr_preset,
                           uint32_t moder,
                           uint32_t otyper,
                           uint32_t ospeedr,
                           uint32_t pupdr,
                           uint32_t afrl,
                           uint32_t afrh)
{
    /* Preset output latches via atomic BSRR BEFORE switching MODER to output (zero glitch) */
    gpio->BSRR    = bsrr_preset;
    gpio->OTYPER  = otyper;
    gpio->OSPEEDR = ospeedr;
    gpio->PUPDR   = pupdr;
    gpio->AFRL    = afrl;
    gpio->AFRH    = afrh;
    gpio->MODER   = moder;
}

KDI1_PRIV_FUNC bool bsp_gpio_verify_cfg_regs(const bsp_gpio_regs_t *gpio,
                                             const bsp_gpio_cfg_expect_t *exp)
{
    bool ok = false;

    if ((gpio != NULL) && (exp != NULL)) {
        ok = (gpio->MODER == exp->moder) &&
             (gpio->OTYPER == exp->otyper) &&
             (gpio->OSPEEDR == exp->ospeedr) &&
             (gpio->PUPDR == exp->pupdr) &&
             (gpio->AFRL == exp->afrl) &&
             (gpio->AFRH == exp->afrh);
    }
    return ok;
}

KDI1_PRIV_FUNC bool bsp_gpio_lock_port(bsp_gpio_regs_t *gpio, uint32_t pin_mask)
{
    bool locked = false;

    if ((gpio != NULL) && (pin_mask != 0u) && ((pin_mask & ~BSP_GPIO_LCKR_ALL_PINS) == 0u)) {
        uint32_t set_val = BSP_GPIO_LCKR_LCKK_Msk | pin_mask;
        uint32_t clr_val = pin_mask;

        /* RM0468 Rev 3 Section 11.4.8 LOCK key write sequence (WP1-10: observed per-write, kills M1) */
#if defined(KDI1_PLATFORM_TEST_HOOKS)
        s_lckr_wr_count = 0u;
#endif
        KDI1_WRITE_LCKR(gpio, set_val);
        KDI1_WRITE_LCKR(gpio, clr_val);
        KDI1_WRITE_LCKR(gpio, set_val);
#if defined(KDI1_PLATFORM_TEST_HOOKS)
        if (s_inject_lckr_fail) {
            gpio->LCKR = clr_val;
        }
#endif
        (void)gpio->LCKR; /* Mandatory read step of RM0468 sequence */
        uint32_t rb = gpio->LCKR;
        locked = ((rb & set_val) == set_val);
    }
    return locked;
}

static KDI1_PRIV_FUNC bool init_gpiod_locked(bsp_gpio_regs_t *gpiod, const bsp_irq_ops_t *irq_ops)
{
    uint32_t bsrr_d = BSP_PIN_CAN_STB_BSRR_SET | BSP_PIN_LV_EN_BSRR_RST;

    uint32_t moder_d =
        PIN2(0u,  GPIO_MODE_AF)     | PIN2(1u,  GPIO_MODE_AF)     |
        PIN2(2u,  GPIO_MODE_OUTPUT) | PIN2(3u,  GPIO_MODE_OUTPUT) |
        PIN2(4u,  GPIO_MODE_ANALOG) |
#if (KDI1_BOARD_REV_D != 0)
        PIN2(5u,  GPIO_MODE_INPUT)  |
#else
        PIN2(5u,  GPIO_MODE_ANALOG) |
#endif
        PIN2(6u,  GPIO_MODE_ANALOG) | PIN2(7u,  GPIO_MODE_ANALOG) |
        PIN2(8u,  GPIO_MODE_AF)     | PIN2(9u,  GPIO_MODE_AF)     |
        PIN2(10u, GPIO_MODE_ANALOG) | PIN2(11u, GPIO_MODE_ANALOG) |
        PIN2(12u, GPIO_MODE_ANALOG) | PIN2(13u, GPIO_MODE_ANALOG) |
        PIN2(14u, GPIO_MODE_ANALOG) | PIN2(15u, GPIO_MODE_ANALOG);

    uint32_t otyper_d  = 0u;
    uint32_t ospeedr_d = PIN2(1u, GPIO_SPEED_HIGH) | PIN2(2u, GPIO_SPEED_LOW) |
                         PIN2(3u, GPIO_SPEED_LOW)  | PIN2(8u, GPIO_SPEED_HIGH);
    uint32_t pupdr_d   = 0u;
    uint32_t afrl_d    = AF_LO(0u, 9u) | AF_LO(1u, 9u);
    uint32_t afrh_d    = AF_HI(8u, 7u) | AF_HI(9u, 7u);

    const bsp_gpio_cfg_expect_t exp_d = {
        .moder   = moder_d,
        .otyper  = otyper_d,
        .ospeedr = ospeedr_d,
        .pupdr   = pupdr_d,
        .afrl    = afrl_d,
        .afrh    = afrh_d
    };

    /* ED-11 binding: mask IRQs via PRIMASK around all GPIOD config writes + single LCKR */
    uint32_t primask = irq_ops->irq_save();

    write_port_cfg(gpiod, bsrr_d, moder_d, otyper_d, ospeedr_d, pupdr_d, afrl_d, afrh_d);
    bool lock_ok = bsp_gpio_lock_port(gpiod, BSP_GPIO_LCKR_ALL_PINS);
#if defined(KDI1_PLATFORM_TEST_HOOKS)
    if (s_inject_cfg_fail) {
        gpiod->MODER ^= 1u;
    }
#endif
    bool cfg_ok  = bsp_gpio_verify_cfg_regs(gpiod, &exp_d);

    irq_ops->irq_restore(primask);
    return lock_ok && cfg_ok;
}

KDI1_PRIV_FUNC bool bsp_pins_init_regs(const bsp_gpio_bank_t *bank, const bsp_irq_ops_t *irq_ops)
{
    bool ok = false;

    if ((bank != NULL) && (irq_ops != NULL) &&
        (irq_ops->irq_save != NULL) && (irq_ops->irq_restore != NULL) &&
        (bank->gpioa != NULL) && (bank->gpiob != NULL) && (bank->gpioc != NULL) &&
        (bank->gpiod != NULL) && (bank->gpioe != NULL)) {

        uint32_t moder_a =
            PIN2(0u,  GPIO_MODE_ANALOG) | PIN2(1u,  GPIO_MODE_AF)     |
            PIN2(2u,  GPIO_MODE_AF)     | PIN2(3u,  GPIO_MODE_ANALOG) |
            PIN2(4u,  GPIO_MODE_ANALOG) | PIN2(5u,  GPIO_MODE_ANALOG) |
            PIN2(6u,  GPIO_MODE_ANALOG) | PIN2(7u,  GPIO_MODE_AF)     |
            PIN2(8u,  GPIO_MODE_ANALOG) | PIN2(9u,  GPIO_MODE_ANALOG) |
            PIN2(10u, GPIO_MODE_ANALOG) | PIN2(11u, GPIO_MODE_ANALOG) |
            PIN2(12u, GPIO_MODE_ANALOG) | PIN2(13u, GPIO_MODE_AF)     |
            PIN2(14u, GPIO_MODE_AF)     | PIN2(15u, GPIO_MODE_ANALOG);
        uint32_t ospeedr_a = PIN2(1u, GPIO_SPEED_VHIGH) | PIN2(2u, GPIO_SPEED_VHIGH) |
                             PIN2(7u, GPIO_SPEED_VHIGH) | PIN2(13u, GPIO_SPEED_VHIGH);
        uint32_t pupdr_a   = PIN2(13u, GPIO_PULL_UP) | PIN2(14u, GPIO_PULL_DOWN);
        uint32_t afrl_a    = AF_LO(1u, 11u) | AF_LO(2u, 11u) | AF_LO(7u, 11u);
        write_port_cfg(bank->gpioa, 0u, moder_a, 0u, ospeedr_a, pupdr_a, afrl_a, 0u);

        uint32_t bsrr_b  = 0x00010000u; /* PB0 RST (bit 16): ETH PHY held in reset */
        uint32_t moder_b =
            PIN2(0u,  GPIO_MODE_OUTPUT) | PIN2(1u,  GPIO_MODE_INPUT)  |
            PIN2(2u,  GPIO_MODE_ANALOG) | PIN2(3u,  GPIO_MODE_AF)     |
            PIN2(4u,  GPIO_MODE_ANALOG) | PIN2(5u,  GPIO_MODE_ANALOG) |
            PIN2(6u,  GPIO_MODE_ANALOG) | PIN2(7u,  GPIO_MODE_ANALOG) |
            PIN2(8u,  GPIO_MODE_ANALOG) | PIN2(9u,  GPIO_MODE_ANALOG) |
            PIN2(10u, GPIO_MODE_ANALOG) | PIN2(11u, GPIO_MODE_AF)     |
            PIN2(12u, GPIO_MODE_AF)     | PIN2(13u, GPIO_MODE_AF)     |
            PIN2(14u, GPIO_MODE_ANALOG) | PIN2(15u, GPIO_MODE_ANALOG);
        /* KDI-1 rev D schematic: R22 10k pull-up to VDDMAC_PHY (hardware lead) -> PB0 open-drain */
        uint32_t otyper_b  = 0x00000001u;
        uint32_t ospeedr_b = PIN2(11u, GPIO_SPEED_VHIGH) | PIN2(12u, GPIO_SPEED_VHIGH) |
                             PIN2(13u, GPIO_SPEED_VHIGH);
        uint32_t afrh_b    = AF_HI(11u, 11u) | AF_HI(12u, 11u) | AF_HI(13u, 11u);
        write_port_cfg(bank->gpiob, bsrr_b, moder_b, otyper_b, ospeedr_b, 0u, 0u, afrh_b);

        uint32_t moder_c =
            PIN2(0u,  GPIO_MODE_ANALOG) | PIN2(1u,  GPIO_MODE_AF)     |
            PIN2(2u,  GPIO_MODE_ANALOG) | PIN2(3u,  GPIO_MODE_ANALOG) |
            PIN2(4u,  GPIO_MODE_AF)     | PIN2(5u,  GPIO_MODE_AF)     |
            PIN2(6u,  GPIO_MODE_ANALOG) | PIN2(7u,  GPIO_MODE_ANALOG) |
            PIN2(8u,  GPIO_MODE_ANALOG) | PIN2(9u,  GPIO_MODE_ANALOG) |
            PIN2(10u, GPIO_MODE_ANALOG) | PIN2(11u, GPIO_MODE_ANALOG) |
            PIN2(12u, GPIO_MODE_ANALOG) | PIN2(13u, GPIO_MODE_ANALOG) |
            PIN2(14u, GPIO_MODE_ANALOG) | PIN2(15u, GPIO_MODE_ANALOG);
        uint32_t ospeedr_c = PIN2(1u, GPIO_SPEED_HIGH) | PIN2(4u, GPIO_SPEED_VHIGH) |
                             PIN2(5u, GPIO_SPEED_VHIGH);
        uint32_t afrl_c    = AF_LO(1u, 11u) | AF_LO(4u, 11u) | AF_LO(5u, 11u);
        write_port_cfg(bank->gpioc, 0u, moder_c, 0u, ospeedr_c, 0u, afrl_c, 0u);

        uint32_t bsrr_e  = 0x00600000u; /* PE5 RST (bit 21), PE6 RST (bit 22): LEDs OFF */
        uint32_t moder_e =
            PIN2(0u,  GPIO_MODE_ANALOG) | PIN2(1u,  GPIO_MODE_ANALOG) |
            PIN2(2u,  GPIO_MODE_INPUT)  | PIN2(3u,  GPIO_MODE_INPUT)  |
            PIN2(4u,  GPIO_MODE_INPUT)  | PIN2(5u,  GPIO_MODE_OUTPUT) |
            PIN2(6u,  GPIO_MODE_OUTPUT) | PIN2(7u,  GPIO_MODE_ANALOG) |
            PIN2(8u,  GPIO_MODE_ANALOG) | PIN2(9u,  GPIO_MODE_ANALOG) |
            PIN2(10u, GPIO_MODE_ANALOG) | PIN2(11u, GPIO_MODE_ANALOG) |
            PIN2(12u, GPIO_MODE_ANALOG) | PIN2(13u, GPIO_MODE_ANALOG) |
            PIN2(14u, GPIO_MODE_ANALOG) | PIN2(15u, GPIO_MODE_ANALOG);
        write_port_cfg(bank->gpioe, bsrr_e, moder_e, 0u, 0u, 0u, 0u, 0u);

        ok = init_gpiod_locked(bank->gpiod, irq_ops);
    }
    return ok;
}

/* WP2-L6-01 / Lead ask-nb5plu: privileged GPIO_SM_0 read-back for SVC 0xCA
 * (BSP_SVC_ID_LV_OUTPUT_VERIFY). Same predicate as WP2 lv_output_regs_verify_config():
 * MODER3 == 01 (GP output), OT3 == 0 (push-pull), PUPDR3 == 00 (no pull),
 * ODR3 == expected_on. PD3 field masks: RM0468 Rev 3 Sections 11.4.1, 11.4.2,
 * 11.4.4, 11.4.6 (MODER bits 7:6, OTYPER bit 3, PUPDR bits 7:6, ODR bit 3). */
#define BSP_PD3_MODER_MASK    (0x000000C0u)
#define BSP_PD3_MODER_OUTPUT  (0x00000040u)
#define BSP_PD3_OTYPER_MASK   (0x00000008u)
#define BSP_PD3_PUPDR_MASK    (0x000000C0u)
#define BSP_PD3_ODR_MASK      (0x00000008u)

#if defined(KDI1_PLATFORM_TEST_HOOKS) && !defined(BUILD_PROFILE_RELEASE)
/* Host mock hook: substitutes the GPIOD register image read by the 0xCA handler. */
static const bsp_gpio_regs_t *s_lv_verify_mock = NULL;

void bsp_pins_test_bind_lv_verify_gpiod(const bsp_gpio_regs_t *gpiod);
void bsp_pins_test_bind_lv_verify_gpiod(const bsp_gpio_regs_t *gpiod)
{
    s_lv_verify_mock = gpiod;
}
#endif

KDI1_PRIV_FUNC bool bsp_pins_lv_output_verify_regs(const bsp_gpio_regs_t *gpiod, bool expected_on)
{
    const bsp_gpio_regs_t *regs = gpiod;
    bool ok = false;

#if defined(KDI1_PLATFORM_TEST_HOOKS) && !defined(BUILD_PROFILE_RELEASE)
    if (s_lv_verify_mock != NULL) {
        regs = s_lv_verify_mock;
    }
#endif
#if defined(PLATFORM_TARGET_STM32H7)
    if (regs == NULL) {
        /* DEV-101: GPIOD base 0x58020C00 (RM0468 Rev 3 Table 7), used when no GPIOD
         * register block has been bound through bsp_svc_bind(). */
        regs = (const bsp_gpio_regs_t *)BSP_GPIOD_BASE_ADDR;
    }
#endif
    if (regs != NULL) {
        const uint32_t exp_odr = expected_on ? BSP_PD3_ODR_MASK : 0u;
        if (((regs->MODER & BSP_PD3_MODER_MASK) == BSP_PD3_MODER_OUTPUT) &&
            ((regs->OTYPER & BSP_PD3_OTYPER_MASK) == 0u) &&
            ((regs->PUPDR & BSP_PD3_PUPDR_MASK) == 0u) &&
            ((regs->ODR & BSP_PD3_ODR_MASK) == exp_odr)) {
            ok = true;
        }
    }
    return ok;
}

#if defined(PLATFORM_TARGET_STM32H7)
static KDI1_PRIV_FUNC uint32_t target_irq_save(void)
{
    uint32_t primask = 0u;
    __asm volatile ("mrs %0, primask" : "=r" (primask) :: "memory");
    __asm volatile ("cpsid i" ::: "memory");
    return primask;
}

static KDI1_PRIV_FUNC void target_irq_restore(uint32_t primask)
{
    __asm volatile ("msr primask, %0" :: "r" (primask) : "memory");
    (void)primask;
}

KDI1_PRIV_FUNC bool bsp_pins_init(void)
{
    /* Enable GPIOA..GPIOE clocks via RCC_AHB4ENR (RM0468 Table 65: offset 0x0E0, bits 4:0) */
    volatile uint32_t *rcc_ahb4enr = (volatile uint32_t *)BSP_RCC_AHB4ENR_ADDR;
    *rcc_ahb4enr |= 0x1Fu;
    (void)*rcc_ahb4enr;

    /* MISRA Rule 11.4 deviation DEV-101: MMIO base address casts from RM0468 Table 7 */
    const bsp_gpio_bank_t bank = {
        .gpioa = (bsp_gpio_regs_t *)BSP_GPIOA_BASE_ADDR,
        .gpiob = (bsp_gpio_regs_t *)BSP_GPIOB_BASE_ADDR,
        .gpioc = (bsp_gpio_regs_t *)BSP_GPIOC_BASE_ADDR,
        .gpiod = (bsp_gpio_regs_t *)BSP_GPIOD_BASE_ADDR,
        .gpioe = (bsp_gpio_regs_t *)BSP_GPIOE_BASE_ADDR
    };
    const bsp_irq_ops_t irq_ops = {
        .irq_save    = target_irq_save,
        .irq_restore = target_irq_restore
    };

    return bsp_pins_init_regs(&bank, &irq_ops);
}
#endif
