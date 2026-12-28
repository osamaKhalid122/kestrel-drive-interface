#ifndef KDI1_FREERTOS_CONFIG_H
#define KDI1_FREERTOS_CONFIG_H

/*
 * KDI-1 WP1 FreeRTOS-Kernel V11.3.3 Configuration (GCC/ARM_CM4_MPU, Wrappers v2)
 *
 * Citations:
 *   - Lead ruling L-26 (R1): FreeRTOS-Kernel V11.3.3, GCC/ARM_CM4_MPU, MPU wrappers v2.
 *   - Vendored V11.3.3 third_party/freertos/portable/GCC/ARM_CM4_MPU/portmacro.h:79-105, 183-191, 206-210, 263-266.
 *   - Vendored V11.3.3 third_party/freertos/portable/GCC/ARM_CM4_MPU/port.c:852-864 (configCHECK_HANDLER_INSTALLATION = 0).
 *   - Vendored V11.3.3 third_party/freertos/include/mpu_syscall_numbers.h:103 (NUM_SYSTEM_CALLS = 70).
 *   - WP1 clock tree (bsp_clock.h): SYSCLK = 400 MHz (VOS1, RM0468 Rev 3).
 */

#ifndef TICK_TYPE_WIDTH_16_BITS
#define TICK_TYPE_WIDTH_16_BITS                        0
#endif
#ifndef TICK_TYPE_WIDTH_32_BITS
#define TICK_TYPE_WIDTH_32_BITS                        1
#endif
#define configTICK_TYPE_WIDTH_IN_BITS                  TICK_TYPE_WIDTH_32_BITS

/* Mandatory Ruling L-26 R1 pins */
#define configUSE_MPU_WRAPPERS_V1                      0
#define configENFORCE_SYSTEM_CALLS_FROM_KERNEL_ONLY    1
#define configTOTAL_MPU_REGIONS                        16
#define configCHECK_HANDLER_INSTALLATION               0
/* Safe on any Cortex-M7 revision; core revision is UNVERIFIED until CPUID read at bring-up. */
#define configENABLE_ERRATA_837070_WORKAROUND          1
#define configSUPPORT_DYNAMIC_ALLOCATION               0
#define configSUPPORT_STATIC_ALLOCATION                1

/* System-call stack size (words) required by portmacro.h:208 when configUSE_MPU_WRAPPERS_V1 == 0 */
#define configSYSTEM_CALL_STACK_SIZE                   128U

/* Clock & tick parameters (WP1 bsp_clock.h: 400 MHz SYSCLK, 1 kHz OS tick) */
#define configCPU_CLOCK_HZ                             (400000000UL)
#define configSYSTICK_CLOCK_HZ                         configCPU_CLOCK_HZ
#define configTICK_RATE_HZ                             (1000UL)

/* Scheduler & interrupt priorities (STM32H723 NVIC uses 4 priority bits) */
#define configMAX_PRIORITIES                           (8U)
#define configPRIO_BITS                                (4U)
#define configLIBRARY_LOWEST_INTERRUPT_PRIORITY        (15U)
#define configLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY   (5U)
#define configKERNEL_INTERRUPT_PRIORITY                (configLIBRARY_LOWEST_INTERRUPT_PRIORITY << (8U - configPRIO_BITS))
#define configMAX_SYSCALL_INTERRUPT_PRIORITY           (configLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY << (8U - configPRIO_BITS))

/* Core scheduler & hook configuration required by FreeRTOS.h V11.3.3 */
#define configUSE_PREEMPTION                           1
#define configUSE_IDLE_HOOK                            0
#define configUSE_TICK_HOOK                            0
/* 256 x 4 B = 1 KiB, matching __idle_stack_size__ = 1K in linker/stm32h723vg.ld */
#define configMINIMAL_STACK_SIZE                       ((unsigned short)256U)

/* Portable task selection (avoids ARM-only clz in portmacro.h when parsed on x86_64 host) */
#define configUSE_PORT_OPTIMISED_TASK_SELECTION        0
#define configENABLE_ACCESS_CONTROL_LIST               0
#define configASSERT_DEFINED                           0


/* Architecture Invariant AI-1 (Lead ruling ask-cuwjaa):
 * safety_ctrl is the SOLE task at priority 6 (highest application priority).
 * FreeRTOS software timers are disabled (configUSE_TIMERS == 0), and any
 * configured timer daemon priority must stay strictly below 6. */
#ifndef configUSE_TIMERS
#define configUSE_TIMERS                               0
#endif
#ifndef configTIMER_TASK_PRIORITY
#define configTIMER_TASK_PRIORITY                      (5U)
#endif
#if defined(__STDC_VERSION__) && (__STDC_VERSION__ >= 201112L)
_Static_assert((configTIMER_TASK_PRIORITY < 6U),
               "AI-1 (ask-cuwjaa): configTIMER_TASK_PRIORITY must be < 6");
#else
typedef char kdi1_ai1_timer_prio_check_t[(configTIMER_TASK_PRIORITY < 6U) ? 1 : -1];
#endif

#endif /* KDI1_FREERTOS_CONFIG_H */
