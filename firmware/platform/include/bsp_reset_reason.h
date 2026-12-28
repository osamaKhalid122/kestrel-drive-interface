#ifndef KDI1_BSP_RESET_REASON_H
#define KDI1_BSP_RESET_REASON_H

#include <stdbool.h>
#include <stdint.h>

/*
 * KDI-1 WP1 Reset Reason Capture & Clear (RM0468 Rev 3 Section 8.7.46, Table 61)
 *
 * RCC_RSR offset 0x0D0 from RCC base 0x58024400 -> 0x580244D0.
 * Bit positions (RM0468 Rev 3 Section 8.7.46):
 *   Bit 16: RMVF      (write 1 to clear all reset flags)
 *   Bit 17: CPURSTF   (CPU reset)
 *   Bit 19: D1RSTF    (D1 power-switch reset)
 *   Bit 20: D2RSTF    (D2 power-switch reset)
 *   Bit 21: BORRSTF   (Brown-out reset)
 *   Bit 22: PINRSTF   (NRST pin reset)
 *   Bit 23: PORRSTF   (POR/PDR reset)
 *   Bit 24: SFTRSTF   (Software reset)
 *   Bit 26: IWDG1RSTF (Independent watchdog reset)
 *   Bit 28: WWDG1RSTF (Window watchdog reset)
 *   Bit 30: LPWRRSTF  (Illegal low-power reset)
 *
 * Access model (CI-703):
 *   Latched once at boot in privileged startup via bsp_reset_reason_capture_regs(),
 *   then RCC_RSR flags are cleared via RMVF. Unprivileged tasks read the latched
 *   value read-only via bsp_reset_reason_get(), which routes through the privileged
 *   SVC getter BSP_SVC_ID_RESET_REASON_GET (keeps s_captured_reason in .privileged_data
 *   and preserves static MPU Region R9 free).
 */

#define BSP_RCC_RSR_ADDR        (0x580244D0u)
#define BSP_RCC_RSR_RMVF_Msk    (0x00010000u) /* Bit 16 */
#define BSP_RCC_RSR_CPU_Msk     (0x00020000u) /* Bit 17 */
#define BSP_RCC_RSR_BOR_Msk     (0x00200000u) /* Bit 21 */
#define BSP_RCC_RSR_PIN_Msk     (0x00400000u) /* Bit 22 */
#define BSP_RCC_RSR_POR_Msk     (0x00800000u) /* Bit 23 */
#define BSP_RCC_RSR_SFT_Msk     (0x01000000u) /* Bit 24 */
#define BSP_RCC_RSR_IWDG1_Msk   (0x04000000u) /* Bit 26 */
#define BSP_RCC_RSR_WWDG1_Msk   (0x10000000u) /* Bit 28 */
#define BSP_RCC_RSR_LPWR_Msk    (0x40000000u) /* Bit 30 */

typedef struct {
    uint32_t raw_rsr;
    bool     iwdg1;
    bool     wwdg1;
    bool     sft;
    bool     por;
    bool     bor;
    bool     pin;
    bool     lpwr;
    bool     cpu;
} bsp_reset_reason_t;

bool bsp_reset_reason_capture_regs(volatile uint32_t *rcc_rsr, bsp_reset_reason_t *out);

/*
 * Return the boot-latched reset reason (CI-703 frozen signature).
 * Routes through privileged SVC getter BSP_SVC_ID_RESET_REASON_GET.
 * @context Unprivileged or privileged task context. Non-blocking, O(1).
 */
bsp_reset_reason_t bsp_reset_reason_get(void);

/*
 * Privileged internal helper returning the latched raw RCC_RSR value for SVC.
 * @context Privileged SVCall handler / startup only.
 */
uint32_t bsp_reset_reason_latched_raw(void);

#if defined(PLATFORM_TARGET_STM32H7)
bool bsp_reset_reason_init(void);
#endif

#endif /* KDI1_BSP_RESET_REASON_H */
