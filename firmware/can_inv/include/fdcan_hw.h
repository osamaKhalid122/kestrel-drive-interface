/*
 * KDI-1 WP4 CAN: thin hardware access layer for FDCAN1 registers, the CAN clock
 * calibration unit (CCU), the message RAM, the FDCAN peripheral clock enable and NVIC.
 *
 * All register access of drv_fdcan goes through fdcan_hw_read32()/fdcan_hw_write32().
 * Target: volatile 32-bit accesses (fdcan_hw_stm32.c). Host: register/RAM model
 * (src/stubs/fdcan_hw_host.c).
 *
 * Citations:
 *   - RM0468 Rev 3 Table 7 (memory map): FDCAN1 0x4000 A000, CAN CCU 0x4000 A800,
 *     CAN message RAM 0x4000 AC00.
 *   - RM0468 Rev 3 section 8.7.45: RCC_APB1HENR offset 0x0EC, bit 8 FDCANEN.
 *     RCC base 0x5802 4400 (WP1 bsp_clock.h, RM0468 Table 65).
 *   - PM0253 (Cortex-M7 programming manual) NVIC: ISER base 0xE000 E100.
 *     RM0468 Rev 3 interrupt table: FDCAN1_IT0 position 19, FDCAN1_IT1 position 21.
 */
#ifndef KDI1_FDCAN_HW_H
#define KDI1_FDCAN_HW_H

#include <stdint.h>

#define FDCAN_HW_FDCAN1_BASE   (0x4000A000u)
#define FDCAN_HW_CCU_BASE      (0x4000A800u)
#define FDCAN_HW_MSG_RAM_BASE  (0x4000AC00u)
#define FDCAN_HW_RCC_APB1HENR  (0x58024400u + 0x0ECu)
#define FDCAN_HW_RCC_FDCANEN   (0x00000100u)
#define FDCAN_HW_NVIC_ISER0    (0xE000E100u)
#define FDCAN_HW_IRQ_IT0       (19u)
#define FDCAN_HW_IRQ_IT1       (21u)

uint32_t fdcan_hw_read32(uint32_t addr);
void     fdcan_hw_write32(uint32_t addr, uint32_t value);

#endif /* KDI1_FDCAN_HW_H */
