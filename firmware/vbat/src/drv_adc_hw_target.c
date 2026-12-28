#include <stdint.h>
#include "drv_adc_hw.h"

/* Target register access. Addresses are peripheral addresses from RM0468 Rev 3 memory map. */
uint32_t drv_adc_hw_read32(uint32_t addr)
{
    /* DEV-305: peripheral access through a volatile pointer built from an integer address. */
    const volatile uint32_t *reg = (const volatile uint32_t *)(uintptr_t)addr;
    return *reg;
}

void drv_adc_hw_write32(uint32_t addr, uint32_t value)
{
    /* DEV-305 */
    volatile uint32_t *reg = (volatile uint32_t *)(uintptr_t)addr;
    *reg = value;
}

void drv_adc_hw_delay_us(uint32_t us)
{
    /* Coarse loop: assumes <= 400 cycles per us at 400 MHz, 4 cycles per iteration assumed.
     * UNVERIFIED timing; only used for startup waits with 2x margin. */
    /* WP3-13 / CERT INT30-C: saturate instead of wrapping the multiply. */
    volatile uint32_t n = (us > (UINT32_MAX / 100u)) ? UINT32_MAX : (us * 100u);
    while (n > 0u) {
        n--;
    }
}
