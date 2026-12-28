#include "lv_output_regs.h"
#include "lv_output_if.h"
#include <stddef.h>

/* ED-11 / DEV-005: Data Synchronization Barrier on Cortex-M7 target,
 * compiler memory barrier on host. */
#ifdef SAFETY_CTRL_TARGET_STM32H7
#define LV_DSB() __asm__ volatile("dsb sy" ::: "memory")
#else
#define LV_DSB() __asm__ volatile("" ::: "memory")
#endif

bool lv_output_regs_verify_config(const lv_gpio_regs_t *regs, bool expected_on)
{
    bool ok = false;

    if (regs != NULL) {
        /* UM2331 GPIO_SM_0 (ED-11): verify MODER3 == 01, OT3 == 0, PUPDR3 == 00, ODR3 == expected */
        const uint32_t exp_odr = expected_on ? LV_PD3_ODR_MASK : 0u;
        if (((regs->MODER & LV_PD3_MODER_MASK) == LV_PD3_MODER_OUTPUT) &&
            ((regs->OTYPER & LV_PD3_OTYPER_MASK) == 0u) &&
            ((regs->PUPDR & LV_PD3_PUPDR_MASK) == 0u) &&
            ((regs->ODR & LV_PD3_ODR_MASK) == exp_odr)) {
            ok = true;
        }
    }
    return ok;
}

bool lv_output_regs_init_safe(lv_gpio_regs_t *regs)
{
    bool ok = false;

    if (regs != NULL) {
        /* Precondition (ED-11): called before scheduler start with IRQs masked
         * (GPIOD is shared with PD0/1 CAN, PD2 CAN_STB, PD8/9 UART3).
         * Step 1 (TSR-01 / WP2-FR-01): Preset PD3 latch LOW via atomic BSRR.BR3
         * (RM0468 §11.4.7). Target writes BSRR only; ODR mirror is host-mock only. */
        regs->BSRR = LV_PD3_BSRR_RESET;
#ifndef SAFETY_CTRL_TARGET_STM32H7
        regs->ODR &= ~LV_PD3_ODR_MASK;
#endif
        LV_DSB();

        /* Step 2: Push-pull (OT3=0, §11.4.2), low speed (§11.4.3), no pull (§11.4.4). */
        regs->OTYPER &= ~LV_PD3_OTYPER_MASK;
        regs->OSPEEDR &= ~LV_PD3_OSPEEDR_MASK;
        regs->PUPDR &= ~LV_PD3_PUPDR_MASK;

        /* Step 3 (TSR-01): Switch MODER3[1:0] to GP output (01, §11.4.1) LAST + DSB. */
        regs->MODER = (regs->MODER & ~LV_PD3_MODER_MASK) | LV_PD3_MODER_OUTPUT;
        LV_DSB();

        /* Step 4 (GPIO_SM_0): Read-back verification. */
        ok = lv_output_regs_verify_config(regs, false);
    }
    return ok;
}

void lv_output_regs_set(lv_gpio_regs_t *regs, bool on)
{
    if (regs != NULL) {
        /* WP2-FR-01: Target writes atomic GPIOD->BSRR ONLY (no RMW on shared GPIOD->ODR).
         * Host mock mirrors ODR so lv_output_regs_verify_config() can read back ODR3. */
        if (on) {
            regs->BSRR = LV_PD3_BSRR_SET;
#ifndef SAFETY_CTRL_TARGET_STM32H7
            regs->ODR |= LV_PD3_ODR_MASK;
#endif
        } else {
            regs->BSRR = LV_PD3_BSRR_RESET;
#ifndef SAFETY_CTRL_TARGET_STM32H7
            regs->ODR &= ~LV_PD3_ODR_MASK;
#endif
        }
        LV_DSB();
    }
}

#ifdef SAFETY_CTRL_TARGET_STM32H7
/* Target direct-register adapter (DEV-003). WP1 wraps these in the privileged
 * FreeRTOS-MPU SVC gateway (AC-03) and performs the single GPIOD_LCKR lock (ED-21). */
void lv_output_init_safe(void)
{
    lv_gpio_regs_t *const gpiod = (lv_gpio_regs_t *)LV_GPIOD_BASE_ADDR;
    /* WP2-FR-07 (MISRA Dir 4.7): Return value intentionally discarded here because
     * lv_output_init_safe() has void interface; safety_ctrl_init() immediately calls
     * lv_output_verify_config(false) and latches non-clearable FAULT_OFF on mismatch. */
    (void)lv_output_regs_init_safe(gpiod);
}

void lv_output_set(bool on)
{
    lv_gpio_regs_t *const gpiod = (lv_gpio_regs_t *)LV_GPIOD_BASE_ADDR;
    lv_output_regs_set(gpiod, on);
}

bool lv_output_verify_config(bool expected_on)
{
    const lv_gpio_regs_t *const gpiod = (const lv_gpio_regs_t *)LV_GPIOD_BASE_ADDR;
    return lv_output_regs_verify_config(gpiod, expected_on);
}
#endif
