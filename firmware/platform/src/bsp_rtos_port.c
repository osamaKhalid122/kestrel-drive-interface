#include "bsp_rtos_port.h"
#include "bsp_svc.h"
#include "bsp_barrier.h"
#include "bsp_config.h"
#include "bsp_freertos_defs.h"
#include <stddef.h>

_Static_assert((uint32_t)portGENERAL_PERIPHERALS_REGION == 12u,
               "Ruling L-26 R4 expects portGENERAL_PERIPHERALS_REGION == 12");
_Static_assert(configCHECK_HANDLER_INSTALLATION == 0,
               "Ruling L-26 R1/F6 requires configCHECK_HANDLER_INSTALLATION == 0 for indirect SVC");
_Static_assert(configUSE_MPU_WRAPPERS_V1 == 0,
               "Ruling L-26 R1 requires MPU wrappers v2 (configUSE_MPU_WRAPPERS_V1 == 0)");
_Static_assert(configCPU_CLOCK_HZ == 400000000UL,
               "Ruling L-26 R4 requires configCPU_CLOCK_HZ == 400 MHz from WP1 clock tree");

#if defined(KDI1_PLATFORM_TEST_HOOKS)
typedef void (*bsp_r12_timer_obs_fn_t)(uint32_t step, uint32_t mpu_rnr, uint32_t mpu_rasr, uint32_t systick_ctrl);
static bsp_r12_timer_obs_fn_t s_r12_obs = NULL;
void bsp_rtos_test_set_r12_obs(bsp_r12_timer_obs_fn_t obs);
void bsp_rtos_test_set_r12_obs(bsp_r12_timer_obs_fn_t obs)
{
    s_r12_obs = obs;
}
#endif

KDI1_PRIV_FUNC bool bsp_rtos_svc_is_kernel_id(uint8_t svc_imm)
{
    uint32_t imm = (uint32_t)svc_imm;
    bool is_syscall = (imm < (uint32_t)NUM_SYSTEM_CALLS);
    bool is_portsvc = (imm >= (uint32_t)portSVC_START_SCHEDULER) &&
                      (imm <= (uint32_t)portSVC_SYSTEM_CALL_EXIT);
    return is_syscall || is_portsvc;
}

KDI1_PRIV_FUNC void bsp_rtos_setup_timer_and_close_r12_regs(bsp_mpu_regs_t *mpu,
                                                            bsp_systick_regs_t *systick)
{
    /* Ruling L-26 R4: Disable R12 (0x40000000..0x5FFFFFFF Unpriv RW from port.c:1319-1325) */
    if (mpu != NULL) {
        mpu->RNR  = (uint32_t)portGENERAL_PERIPHERALS_REGION;
        mpu->RASR = 0u;
        bsp_dsb();
        bsp_isb();
#if defined(KDI1_PLATFORM_TEST_HOOKS)
        if ((s_r12_obs != NULL) && (systick != NULL)) {
            s_r12_obs(1u, mpu->RNR, mpu->RASR, systick->CTRL);
        }
#endif
    }

    /* Identical to vendored V11.3.3 port.c:1225-1234 */
    if (systick != NULL) {
        systick->CTRL = 0u;
        systick->VAL  = 0u;
        systick->LOAD = ((uint32_t)configSYSTICK_CLOCK_HZ / (uint32_t)configTICK_RATE_HZ) - 1u;
        systick->CTRL = BSP_SYSTICK_CTRL_CLKSRC_Msk |
                        BSP_SYSTICK_CTRL_TICKINT_Msk |
                        BSP_SYSTICK_CTRL_ENABLE_Msk;
#if defined(KDI1_PLATFORM_TEST_HOOKS)
        if ((s_r12_obs != NULL) && (mpu != NULL)) {
            s_r12_obs(2u, mpu->RNR, mpu->RASR, systick->CTRL);
        }
#endif
    }
}

#if defined(PLATFORM_TARGET_STM32H7)

KDI1_PRIV_FUNC void vPortSetupTimerInterrupt(void)
{
    /* MISRA Rule 11.4 deviation DEV-101: MMIO base casts (PM0253 Table 84 & Sec 4.5.1) */
    bsp_mpu_regs_t     *mpu     = (bsp_mpu_regs_t *)BSP_MPU_BASE_ADDR;
    bsp_systick_regs_t *systick = (bsp_systick_regs_t *)BSP_SYSTICK_BASE_ADDR;
    bsp_rtos_setup_timer_and_close_r12_regs(mpu, systick);
}

/*
 * Ruling L-26 R2: Naked Cortex-M7 SVC_Handler.
 * MISRA Dir 4.3 / Rule 1.2 deviation DEV-106: naked assembly exception trampoline
 * required by ARMv7E-M SVCall ABI to inspect stacked PC (port.c:395-401) and branch
 * to vPortSVCHandler with r0-r3, r12 and LR completely unchanged.
 */
KDI1_PRIV_FUNC __attribute__((naked)) void SVC_Handler(void)
{
    __asm volatile (
        ".syntax unified                \n"
        "push {r0-r3}                   \n"
        "tst lr, #4                     \n"
        "ite eq                         \n"
        "addeq r0, sp, #16              \n"
        "mrsne r0, psp                  \n"
        "ldr r1, [r0, #24]              \n"
        "ldrb r2, [r1, #-2]             \n"
        "cmp r2, %[num_sys]             \n"
        "blo 1f                         \n"
        "cmp r2, %[svc_min]             \n"
        "blo 2f                         \n"
        "cmp r2, %[svc_max]             \n"
        "bls 1f                         \n"
        "2:                             \n"
        "mov r1, r2                     \n"
        "mov r2, lr                     \n"
        "push {r4, lr}                  \n"
        "bl bsp_svc_trap_dispatch       \n"
        "pop {r4, lr}                   \n"
        "add sp, sp, #16                \n"
        "bx lr                          \n"
        "1:                             \n"
        "pop {r0-r3}                    \n"
        "b vPortSVCHandler              \n"
        :
        : [num_sys] "i" (NUM_SYSTEM_CALLS),
          [svc_min] "i" (portSVC_START_SCHEDULER),
          [svc_max] "i" (portSVC_SYSTEM_CALL_EXIT)
        : "memory"
    );
}

#else

static bsp_mpu_regs_t          *s_host_mpu        = NULL;
static bsp_systick_regs_t      *s_host_systick    = NULL;
static bsp_rtos_kernel_svc_fn_t s_host_kernel_svc = NULL;

void bsp_rtos_host_bind_timer_regs(bsp_mpu_regs_t *mpu, bsp_systick_regs_t *systick)
{
    s_host_mpu     = mpu;
    s_host_systick = systick;
}

void bsp_rtos_host_bind_kernel_svc(bsp_rtos_kernel_svc_fn_t fn)
{
    s_host_kernel_svc = fn;
}

KDI1_PRIV_FUNC void vPortSetupTimerInterrupt(void)
{
    bsp_rtos_setup_timer_and_close_r12_regs(s_host_mpu, s_host_systick);
}

KDI1_PRIV_FUNC bsp_svc_route_t bsp_rtos_svc_route(uint8_t svc_imm,
                                                  uint32_t exc_return,
                                                  uint32_t *stacked_frame,
                                                  const bsp_svc_host_regs_t *entry_regs)
{
    bsp_svc_route_t route = BSP_SVC_ROUTE_BSP;

    if (bsp_rtos_svc_is_kernel_id(svc_imm)) {
        route = BSP_SVC_ROUTE_KERNEL;
        if (s_host_kernel_svc != NULL) {
            s_host_kernel_svc(svc_imm, entry_regs);
        }
    } else {
        bsp_svc_trap_dispatch(stacked_frame, svc_imm, exc_return);
    }
    return route;
}

#endif
