#ifndef KDI1_BSP_RTOS_PORT_H
#define KDI1_BSP_RTOS_PORT_H

#include <stdbool.h>
#include <stdint.h>
#include "bsp_mpu.h"

/*
 * KDI-1 WP1 FreeRTOS-Kernel V11.3.3 Port Hooks (Lead Ruling L-26 R2 & R4)
 *
 * Citations (vendored third_party/freertos/):
 *   - portable/GCC/ARM_CM4_MPU/port.c:395-417 (vPortSVCHandler indirect routing)
 *   - portable/GCC/ARM_CM4_MPU/port.c:852-864 (configCHECK_HANDLER_INSTALLATION = 0)
 *   - portable/GCC/ARM_CM4_MPU/port.c:977-982 (xPortStartScheduler -> prvSetupMPU -> vPortSetupTimerInterrupt)
 *   - portable/GCC/ARM_CM4_MPU/port.c:1225-1234 (weak vPortSetupTimerInterrupt default SysTick setup)
 *   - portable/GCC/ARM_CM4_MPU/port.c:1319-1325 (prvSetupMPU enables R12 0x40000000..0x5FFFFFFF Unpriv RW)
 *   - portable/GCC/ARM_CM4_MPU/portmacro.h:184 (portGENERAL_PERIPHERALS_REGION = 12)
 */

#define BSP_SYSTICK_BASE_ADDR        (0xE000E010u) /* PM0253 Section 4.5.1 / port.c:81 */
#define BSP_SYSTICK_CTRL_ENABLE_Msk  (0x00000001u) /* port.c:112 portNVIC_SYSTICK_ENABLE */
#define BSP_SYSTICK_CTRL_TICKINT_Msk (0x00000002u) /* port.c:111 portNVIC_SYSTICK_INT */
#define BSP_SYSTICK_CTRL_CLKSRC_Msk  (0x00000004u) /* PM0253 Sec 4.5.1 / portNVIC_SYSTICK_CLK */

typedef struct {
    volatile uint32_t CTRL;
    volatile uint32_t LOAD;
    volatile uint32_t VAL;
    volatile uint32_t CALIB;
} bsp_systick_regs_t;

typedef enum {
    BSP_SVC_ROUTE_KERNEL = 0u,
    BSP_SVC_ROUTE_BSP    = 1u
} bsp_svc_route_t;

bool bsp_rtos_svc_is_kernel_id(uint8_t svc_imm);
void bsp_rtos_setup_timer_and_close_r12_regs(bsp_mpu_regs_t *mpu, bsp_systick_regs_t *systick);
void vPortSetupTimerInterrupt(void);

#if defined(PLATFORM_TARGET_STM32H7)
void SVC_Handler(void);
void vPortSVCHandler(void);
#else
typedef struct {
    uint32_t r0;
    uint32_t r1;
    uint32_t r2;
    uint32_t r3;
    uint32_t r12;
    uint32_t lr;
} bsp_svc_host_regs_t;

typedef void (*bsp_rtos_kernel_svc_fn_t)(uint8_t svc_imm, const bsp_svc_host_regs_t *regs);

void bsp_rtos_host_bind_timer_regs(bsp_mpu_regs_t *mpu, bsp_systick_regs_t *systick);
void bsp_rtos_host_bind_kernel_svc(bsp_rtos_kernel_svc_fn_t fn);
bsp_svc_route_t bsp_rtos_svc_route(uint8_t svc_imm,
                                   uint32_t exc_return,
                                   uint32_t *stacked_frame,
                                   const bsp_svc_host_regs_t *entry_regs);
#endif

#if (defined(KDI1_TEST_HOOKS) || defined(KDI1_PLATFORM_TEST_HOOKS)) && defined(BUILD_PROFILE_RELEASE)
#error "WP1-P2-06: Test hook defines (KDI1_TEST_HOOKS / KDI1_PLATFORM_TEST_HOOKS) are forbidden in RELEASE builds"
#endif

#endif /* KDI1_BSP_RTOS_PORT_H */
