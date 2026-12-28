#ifndef LV_OUTPUT_REGS_H
#define LV_OUTPUT_REGS_H

#include <stdbool.h>
#include <stdint.h>

/* STM32H723 GPIOD register layout (RM0468 Rev 3 §2.4, §11.4.1-§11.4.7)
 * Base address: 0x5802 0C00 (AHB4)
 * Reset values for Port D:
 *   MODER   (0x00): 0xFFFF FFFF (all pins analog 11, RM0468 §11.4.1 p.518)
 *   OTYPER  (0x04): 0x0000 0000 (push-pull 0, RM0468 §11.4.2 p.518)
 *   OSPEEDR (0x08): 0x0000 0000 (low speed 00, RM0468 §11.4.3 p.518)
 *   PUPDR   (0x0C): 0x0000 0000 (no pull 00, RM0468 §11.4.4 p.519)
 *   IDR     (0x10): read-only input data (RM0468 §11.4.5 p.520)
 *   ODR     (0x14): 0x0000 0000 (output data, RM0468 §11.4.6 p.520)
 *   BSRR    (0x18): 0x0000 0000 (write-only set/reset, RM0468 §11.4.7 p.521) */
#ifdef SAFETY_CTRL_TARGET_STM32H7
#define LV_GPIOD_BASE_ADDR       (0x58020C00u)
#endif
#define LV_PD3_MODER_MASK        (0x000000C0u) /* MODER3[1:0] = bits 7:6 */
#define LV_PD3_MODER_OUTPUT      (0x00000040u) /* 01: GP output */
#define LV_PD3_OTYPER_MASK       (0x00000008u) /* OT3 = bit 3, 0 = push-pull */
#define LV_PD3_OSPEEDR_MASK      (0x000000C0u) /* OSPEEDR3[1:0] = bits 7:6 */
#define LV_PD3_PUPDR_MASK        (0x000000C0u) /* PUPDR3[1:0] = bits 7:6 */
#define LV_PD3_ODR_MASK          (0x00000008u) /* ODR3 = bit 3 */
#define LV_PD3_BSRR_SET          (0x00000008u) /* BS3 = bit 3 */
#define LV_PD3_BSRR_RESET        (0x00080000u) /* BR3 = bit 19 */

typedef struct {
    volatile uint32_t MODER;   /* offset 0x00 */
    volatile uint32_t OTYPER;  /* offset 0x04 */
    volatile uint32_t OSPEEDR; /* offset 0x08 */
    volatile uint32_t PUPDR;   /* offset 0x0C */
    volatile uint32_t IDR;     /* offset 0x10 */
    volatile uint32_t ODR;     /* offset 0x14 */
    volatile uint32_t BSRR;    /* offset 0x18 */
} lv_gpio_regs_t;

bool lv_output_regs_verify_config(const lv_gpio_regs_t *regs, bool expected_on);
bool lv_output_regs_init_safe(lv_gpio_regs_t *regs);
void lv_output_regs_set(lv_gpio_regs_t *regs, bool on);

#endif /* LV_OUTPUT_REGS_H */
