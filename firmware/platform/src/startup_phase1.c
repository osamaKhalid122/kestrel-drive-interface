#include <stdint.h>
#include <stddef.h>
#include "bsp_config.h"
#include "bsp_clock.h"
#include "bsp_mpu.h"
#include "bsp_pins.h"
#include "bsp_reset_reason.h"
#include "bsp_iwdg.h"
#include "bsp_rtos_port.h"

#if defined(PLATFORM_TARGET_STM32H7)

extern uint32_t kdi1_ld_estack;
extern uint32_t kdi1_ld_sidata;
extern uint32_t kdi1_ld_sdata;
extern uint32_t kdi1_ld_edata;
extern uint32_t kdi1_ld_sbss;
extern uint32_t kdi1_ld_ebss;
extern uint64_t kdi1_ld_dtcm_zero_start;
extern uint64_t kdi1_ld_dtcm_zero_end;

void Reset_Handler(void);
void Default_Handler(void);
void wp1_wp2_app_start(void) __attribute__((weak));
void vPortSVCHandler(void) __attribute__((weak));

KDI1_PRIV_FUNC void vPortSVCHandler(void)
{
    for (;;) {
        __asm volatile ("nop");
    }
}

KDI1_PRIV_FUNC void wp1_wp2_app_start(void)
{
    vPortSetupTimerInterrupt();
    for (;;) {
        __asm volatile ("wfi");
    }
}

KDI1_PRIV_FUNC void Default_Handler(void)
{
    for (;;) {
        __asm volatile ("nop");
    }
}

KDI1_PRIV_FUNC void Reset_Handler(void)
{
    volatile uint64_t *dtcm_p = &kdi1_ld_dtcm_zero_start;
    while ((uintptr_t)dtcm_p < (uintptr_t)&kdi1_ld_dtcm_zero_end) {
        *dtcm_p = 0ULL;
        dtcm_p++;
    }
    __asm volatile ("dsb" ::: "memory");

    volatile uint32_t *cpacr = (volatile uint32_t *)0xE000ED88u;
    *cpacr |= 0x00F00000u;
    __asm volatile ("dsb" ::: "memory");
    __asm volatile ("isb" ::: "memory");

    const uint32_t *src = &kdi1_ld_sidata;
    volatile uint32_t *dst = &kdi1_ld_sdata;
    while ((uintptr_t)dst < (uintptr_t)&kdi1_ld_edata) {
        *dst = *src;
        dst++;
        src++;
    }

    dst = &kdi1_ld_sbss;
    while ((uintptr_t)dst < (uintptr_t)&kdi1_ld_ebss) {
        *dst = 0u;
        dst++;
    }

    (void)bsp_reset_reason_init();
    if (bsp_pins_init()) {
        if (bsp_clock_init()) {
            if (bsp_mpu_init()) {
                wp1_wp2_app_start();
            }
        }
    }

    for (;;) {
        __asm volatile ("wfi");
    }
}

typedef void (*isr_fn_t)(void);
extern const isr_fn_t g_pfnVectors[16];

__attribute__((section(".isr_vector"), used))
const isr_fn_t g_pfnVectors[16] = {
    (isr_fn_t)(uintptr_t)&kdi1_ld_estack,
    Reset_Handler,
    Default_Handler,
    Default_Handler,
    Default_Handler,
    Default_Handler,
    Default_Handler,
    0, 0, 0, 0,
    SVC_Handler,                   /* 11: SVCall (Ruling L-26 R2 naked trampoline) */
    Default_Handler,
    0,
    Default_Handler,
    Default_Handler
};

#else
typedef int kdi1_startup_phase1_host_dummy_t;
#endif

#if !defined(KDI1_HOST_BUILD)
void *memset(void *dst, int c, size_t n);
void *memcpy(void *dst, const void *src, size_t n);

void *memset(void *dst, int c, size_t n)
{
    uint8_t *p = (uint8_t *)dst;
    uint8_t  v = (uint8_t)c;
    for (size_t i = 0u; i < n; i++) {
        p[i] = v;
    }
    return dst;
}

void *memcpy(void *dst, const void *src, size_t n)
{
    uint8_t       *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    for (size_t i = 0u; i < n; i++) {
        d[i] = s[i];
    }
    return dst;
}
#endif
