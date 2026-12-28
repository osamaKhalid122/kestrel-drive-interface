/*
 * KDI-1 WP4 CAN: target implementation of the hardware access layer.
 * Compiled only for the Cortex-M7 target (CAN_INV_TARGET_STM32H7).
 */
#include "fdcan_hw.h"

#if defined(CAN_INV_TARGET_STM32H7)

uint32_t fdcan_hw_read32(uint32_t addr)
{
    const volatile uint32_t *reg = (const volatile uint32_t *)(uintptr_t)addr;

    return *reg;
}

void fdcan_hw_write32(uint32_t addr, uint32_t value)
{
    volatile uint32_t *reg = (volatile uint32_t *)(uintptr_t)addr;

    *reg = value;
}

#endif /* CAN_INV_TARGET_STM32H7 */
