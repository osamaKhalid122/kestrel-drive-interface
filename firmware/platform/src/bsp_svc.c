#include "bsp_svc.h"
#include "bsp_pd2.h"
#include "bsp_pins.h"
#include "bsp_iwdg.h"
#include "bsp_reset_reason.h"
#include "osal.h"
#include "bsp_barrier.h"
#include "bsp_config.h"
#include <stddef.h>
#include "bsp_freertos_defs.h"

/* L-26 R2: Compile-time proof that EVERY KDI-1 BSP SVC ID is strictly outside
 * FreeRTOS-Kernel V11.3.3 syscalls (0..NUM_SYSTEM_CALLS-1 = 0..69) and portSVC
 * (portSVC_START_SCHEDULER=100 .. portSVC_SYSTEM_CALL_EXIT=103), and fits 8-bit imm. */
#define BSP_SVC_ASSERT_SAFE_ID(id_) \
    _Static_assert((((uint32_t)(id_) >= (uint32_t)NUM_SYSTEM_CALLS) && \
                    ((uint32_t)(id_) > (uint32_t)portSVC_SYSTEM_CALL_EXIT) && \
                    ((uint32_t)(id_) <= 0xFFu)), \
                   "L-26 R2 violation: KDI-1 BSP SVC ID collides with FreeRTOS-Kernel V11.3.3")

BSP_SVC_ASSERT_SAFE_ID(BSP_SVC_ID_LV_OUTPUT_SET);
BSP_SVC_ASSERT_SAFE_ID(BSP_SVC_ID_IWDG_REFRESH);
BSP_SVC_ASSERT_SAFE_ID(BSP_SVC_ID_PD2_CAN_STB);
BSP_SVC_ASSERT_SAFE_ID(BSP_SVC_ID_PD2_CAN_STB_GET);
BSP_SVC_ASSERT_SAFE_ID(BSP_SVC_ID_LED_SET);
BSP_SVC_ASSERT_SAFE_ID(BSP_SVC_ID_STATUS_IN_GET);
BSP_SVC_ASSERT_SAFE_ID(BSP_SVC_ID_RESET_REASON_GET);
BSP_SVC_ASSERT_SAFE_ID(BSP_SVC_ID_SUPERVISION_CHECKIN_SAFETY);
BSP_SVC_ASSERT_SAFE_ID(BSP_SVC_ID_SUPERVISION_CHECKIN_QM);
BSP_SVC_ASSERT_SAFE_ID(BSP_SVC_ID_FDCAN_SHUTDOWN);
BSP_SVC_ASSERT_SAFE_ID(BSP_SVC_ID_LV_OUTPUT_VERIFY);
BSP_SVC_ASSERT_SAFE_ID(BSP_SVC_ID_ETH_MDIO_READ);
BSP_SVC_ASSERT_SAFE_ID(BSP_SVC_ID_ETH_MDIO_WRITE);
BSP_SVC_ASSERT_SAFE_ID(BSP_SVC_ID_ETH_PHY_RST_ASSERT);
BSP_SVC_ASSERT_SAFE_ID(BSP_SVC_ID_ETH_PHY_RST_RELEASE);
BSP_SVC_ASSERT_SAFE_ID(BSP_SVC_ID_ETH_PHY_RST_IS_REL);
BSP_SVC_ASSERT_SAFE_ID(BSP_SVC_ID_ETH_MAC_READ);
BSP_SVC_ASSERT_SAFE_ID(BSP_SVC_ID_ETH_MAC_WRITE);
BSP_SVC_ASSERT_SAFE_ID(BSP_SVC_ID_ETH_DMA_DESC_READ);
BSP_SVC_ASSERT_SAFE_ID(BSP_SVC_ID_ETH_DMA_DESC_WRITE);
BSP_SVC_ASSERT_SAFE_ID(BSP_SVC_ID_ETH_INT_FLAG_TAKE);

#define BSP_PIN_CAN_STB_BSRR_RST   (0x00040000u) /* PD2 RST (bit 18) */
#define BSP_PIN_CAN_STB_ODR_Msk    (0x00000004u) /* PD2 ODR (bit 2) */
#define BSP_PIN_LV_EN_BSRR_SET     (0x00000008u) /* PD3 SET (bit 3) */
#define BSP_PIN_LED_HB_BSRR_SET    (0x00000020u) /* PE5 SET (bit 5) */
#define BSP_PIN_LED_HB_BSRR_RST    (0x00200000u) /* PE5 RST (bit 21) */
#define BSP_PIN_LED_CAN_BSRR_SET   (0x00000040u) /* PE6 SET (bit 6) */
#define BSP_PIN_LED_CAN_BSRR_RST   (0x00400000u) /* PE6 RST (bit 22) */
#define BSP_PIN_EXT_GPIO_SHIFT     (2u)          /* PE2..PE4 = bits 2..4 of GPIOE->IDR */

/* L-27 §4: s_svc_ctx holds ONLY privileged bindings — NO active_caller_handle / active_in_isr */
typedef struct {
    const void              *safety_ctrl_handle;
    const void              *can_inv_handle;
    const void              *monitor_handle;
    const void              *eth_net_handle;
    bsp_gpio_regs_t         *gpiod;
    bsp_gpio_regs_t         *gpioe;
    bsp_iwdg_regs_t         *iwdg;
    volatile uint32_t       *nvic_icer;
    volatile uint32_t       *rcc_apb1henr;
    bsp_svc_sup_safety_fn_t  sup_safety_fn;
    bsp_svc_sup_qm_fn_t      sup_qm_fn;
} bsp_svc_ctx_t;

static bsp_svc_ctx_t s_svc_ctx = {
    .safety_ctrl_handle = NULL,
    .can_inv_handle     = NULL,
    .monitor_handle     = NULL,
    .eth_net_handle     = NULL,
    .gpiod              = NULL,
    .gpioe              = NULL,
    .iwdg               = NULL,
    .nvic_icer          = NULL,
    .rcc_apb1henr       = NULL,
    .sup_safety_fn      = NULL,
    .sup_qm_fn          = NULL
};

/* L-27 §4: Caller identity derived exclusively from xTaskGetCurrentTaskHandle() in handler mode */
KDI1_PRIV_FUNC void *xTaskGetCurrentTaskHandle(void);

#if defined(KDI1_PLATFORM_TEST_HOOKS)
static void *s_host_current_task = NULL;

typedef void (*bsp_fdcan_shutdown_obs_fn_t)(uint32_t step, uint32_t icer0, uint32_t icer1, uint32_t apb1henr);
static bsp_fdcan_shutdown_obs_fn_t s_fdcan_shutdown_obs = NULL;

void bsp_svc_test_set_fdcan_shutdown_obs(bsp_fdcan_shutdown_obs_fn_t obs);
void bsp_svc_test_set_fdcan_shutdown_obs(bsp_fdcan_shutdown_obs_fn_t obs)
{
    s_fdcan_shutdown_obs = obs;
}

KDI1_PRIV_FUNC void *xTaskGetCurrentTaskHandle(void)
{
    return s_host_current_task;
}

void bsp_svc_set_active_caller(const void *caller_handle);
KDI1_PRIV_FUNC void bsp_svc_set_active_caller(const void *caller_handle)
{
    union { const void *c; void *m; } u;
    u.c = caller_handle;
    s_host_current_task = u.m;
}
#else
/* Weak fallback for standalone M7 ELF link before FreeRTOS tasks.c is linked */
extern void *xTaskGetCurrentTaskHandle(void);
__attribute__((weak)) KDI1_PRIV_FUNC void *xTaskGetCurrentTaskHandle(void)
{
    return NULL;
}
#endif

void bsp_svc_bind(const void *safety_ctrl_handle,
                  const void *can_inv_handle,
                  bsp_gpio_regs_t *gpiod,
                  bsp_iwdg_regs_t *iwdg);
void bsp_svc_bind_gpioe(const void *monitor_handle, bsp_gpio_regs_t *gpioe);

KDI1_PRIV_FUNC void bsp_svc_bind(const void *safety_ctrl_handle,
                                 const void *can_inv_handle,
                                 bsp_gpio_regs_t *gpiod,
                                 bsp_iwdg_regs_t *iwdg)
{
    s_svc_ctx.safety_ctrl_handle = safety_ctrl_handle;
    s_svc_ctx.can_inv_handle     = can_inv_handle;
    s_svc_ctx.gpiod              = gpiod;
    s_svc_ctx.iwdg               = iwdg;
    s_svc_ctx.nvic_icer          = NULL;
    s_svc_ctx.rcc_apb1henr       = NULL;
}

KDI1_PRIV_FUNC void bsp_svc_bind_gpioe(const void *monitor_handle, bsp_gpio_regs_t *gpioe)
{
    s_svc_ctx.monitor_handle = monitor_handle;
    s_svc_ctx.gpioe          = gpioe;
}

KDI1_PRIV_FUNC void bsp_svc_bind_supervision(bsp_svc_sup_safety_fn_t safety_fn,
                                             bsp_svc_sup_qm_fn_t qm_fn)
{
    s_svc_ctx.sup_safety_fn = safety_fn;
    s_svc_ctx.sup_qm_fn     = qm_fn;
}

KDI1_PRIV_FUNC void bsp_svc_bind_fdcan_shutdown_regs(volatile uint32_t *nvic_icer,
                                                     volatile uint32_t *rcc_apb1henr)
{
    s_svc_ctx.nvic_icer    = nvic_icer;
    s_svc_ctx.rcc_apb1henr = rcc_apb1henr;
}

KDI1_PRIV_FUNC void bsp_svc_bind_eth_caller(const void *eth_net_handle)
{
    s_svc_ctx.eth_net_handle = eth_net_handle;
}

static KDI1_PRIV_FUNC bool is_eth_svc_id(uint32_t raw_id)
{
    return (raw_id >= (uint32_t)BSP_SVC_ID_ETH_MDIO_READ) &&
           (raw_id <= (uint32_t)BSP_SVC_ID_ETH_INT_FLAG_TAKE);
}

/* L-27 §1 & §6: Privileged-only internal dispatcher — unreachable from unprivileged code */
static KDI1_PRIV_FUNC bsp_svc_status_t dispatch_internal(const void *caller_handle,
                                                         uint32_t id,
                                                         uint32_t arg0,
                                                         uint32_t arg1,
                                                         uint32_t arg2,
                                                         uint32_t *out_val)
{
    bsp_svc_status_t st = BSP_SVC_ERR_BAD_ID;

    if (id == (uint32_t)BSP_SVC_ID_LV_OUTPUT_SET) {
        if ((caller_handle == NULL) || (caller_handle != s_svc_ctx.safety_ctrl_handle) ||
            (s_svc_ctx.gpiod == NULL)) {
            st = BSP_SVC_ERR_CALLER;
        } else if (arg0 > 1u) {
            st = BSP_SVC_ERR_BAD_ARG;
        } else {
            s_svc_ctx.gpiod->BSRR = (arg0 == 1u) ? BSP_PIN_LV_EN_BSRR_SET : BSP_PIN_LV_EN_BSRR_RST;
            st = BSP_SVC_OK;
        }
    } else if (id == (uint32_t)BSP_SVC_ID_IWDG_REFRESH) {
        if ((caller_handle == NULL) || (caller_handle != s_svc_ctx.safety_ctrl_handle) ||
            (s_svc_ctx.iwdg == NULL)) {
            st = BSP_SVC_ERR_CALLER;
        } else {
            bsp_iwdg_refresh_regs(s_svc_ctx.iwdg);
            st = BSP_SVC_OK;
        }
    } else if (id == (uint32_t)BSP_SVC_ID_PD2_CAN_STB) {
        if ((caller_handle == NULL) || (caller_handle != s_svc_ctx.can_inv_handle) ||
            (s_svc_ctx.gpiod == NULL)) {
            st = BSP_SVC_ERR_CALLER;
        } else if (arg0 > 1u) {
            st = BSP_SVC_ERR_BAD_ARG;
        } else {
            bool standby = (arg0 == 1u);
            s_svc_ctx.gpiod->BSRR = standby ? BSP_PIN_CAN_STB_BSRR_SET : BSP_PIN_CAN_STB_BSRR_RST;
#if !defined(PLATFORM_TARGET_STM32H7)
            if (standby) {
                s_svc_ctx.gpiod->ODR |= BSP_PIN_CAN_STB_ODR_Msk;
            } else {
                s_svc_ctx.gpiod->ODR &= ~BSP_PIN_CAN_STB_ODR_Msk;
            }
#endif
            st = BSP_SVC_OK;
        }
    } else if (id == (uint32_t)BSP_SVC_ID_PD2_CAN_STB_GET) {
        if ((caller_handle == NULL) || (caller_handle != s_svc_ctx.can_inv_handle) ||
            (s_svc_ctx.gpiod == NULL)) {
            st = BSP_SVC_ERR_CALLER;
        } else {
            bool standby = ((s_svc_ctx.gpiod->ODR & BSP_PIN_CAN_STB_ODR_Msk) != 0u);
            st = standby ? BSP_SVC_OK_TRUE : BSP_SVC_OK;
        }
    } else if (id == (uint32_t)BSP_SVC_ID_LED_SET) {
        if ((caller_handle == NULL) || (caller_handle != s_svc_ctx.monitor_handle) ||
            (s_svc_ctx.gpioe == NULL)) {
            st = BSP_SVC_ERR_CALLER;
        } else if (arg0 > 3u) {
            st = BSP_SVC_ERR_BAD_ARG;
        } else {
            uint32_t led_idx = arg0 >> 1u;
            bool     on      = ((arg0 & 1u) != 0u);
            if (led_idx == (uint32_t)BSP_LED_HEARTBEAT) {
                s_svc_ctx.gpioe->BSRR = on ? BSP_PIN_LED_HB_BSRR_SET : BSP_PIN_LED_HB_BSRR_RST;
            } else {
                s_svc_ctx.gpioe->BSRR = on ? BSP_PIN_LED_CAN_BSRR_SET : BSP_PIN_LED_CAN_BSRR_RST;
            }
            st = BSP_SVC_OK;
        }
    } else if (id == (uint32_t)BSP_SVC_ID_STATUS_IN_GET) {
        if ((caller_handle == NULL) || (s_svc_ctx.gpioe == NULL)) {
            st = BSP_SVC_ERR_CALLER;
        } else if (arg0 > (uint32_t)BSP_STATUS_IN_EXT_GPIO_2) {
            st = BSP_SVC_ERR_BAD_ARG;
        } else {
            uint32_t mask = (uint32_t)1u << (BSP_PIN_EXT_GPIO_SHIFT + arg0);
            bool     high = ((s_svc_ctx.gpioe->IDR & mask) != 0u);
            st = high ? BSP_SVC_OK_TRUE : BSP_SVC_OK;
        }
    } else if (id == (uint32_t)BSP_SVC_ID_RESET_REASON_GET) {
        if (caller_handle == NULL) {
            st = BSP_SVC_ERR_CALLER;
        } else {
            if (out_val != NULL) {
                *out_val = bsp_reset_reason_latched_raw();
            }
            st = BSP_SVC_OK;
        }
    } else if (id == (uint32_t)BSP_SVC_ID_SUPERVISION_CHECKIN_SAFETY) {
        if ((s_svc_ctx.sup_safety_fn == NULL) || (caller_handle == NULL)) {
            st = BSP_SVC_ERR_CALLER;
        } else {
            uint32_t sup_res = s_svc_ctx.sup_safety_fn(caller_handle, false, arg0, arg1, arg2);
            if (out_val != NULL) {
                *out_val = sup_res;
            }
            st = BSP_SVC_OK;
        }
    } else if (id == (uint32_t)BSP_SVC_ID_SUPERVISION_CHECKIN_QM) {
        if ((s_svc_ctx.sup_qm_fn == NULL) || (caller_handle == NULL)) {
            st = BSP_SVC_ERR_CALLER;
        } else {
            uint32_t sup_res = s_svc_ctx.sup_qm_fn(caller_handle, false, arg0, arg1, arg2);
            if (out_val != NULL) {
                *out_val = sup_res;
            }
            st = BSP_SVC_OK;
        }
    } else if (id == (uint32_t)BSP_SVC_ID_FDCAN_SHUTDOWN) {
        bool pre_sched = !osal_scheduler_started();
        if ((!pre_sched) && ((caller_handle == NULL) || (caller_handle != s_svc_ctx.can_inv_handle))) {
            st = BSP_SVC_ERR_CALLER;
        } else {
            /* Step 1: Disable FDCAN1_IT0 (IRQ 19), FDCAN1_IT1 (IRQ 21), FDCAN_CAL (IRQ 63) */
            if (s_svc_ctx.nvic_icer != NULL) {
                s_svc_ctx.nvic_icer[0] = BSP_FDCAN1_NVIC_ICER0_Msk;
                s_svc_ctx.nvic_icer[1] = BSP_FDCAN_CAL_NVIC_ICER1_Msk;
                bsp_dsb();
                bsp_isb();
            }
#if defined(KDI1_PLATFORM_TEST_HOOKS)
            if ((s_fdcan_shutdown_obs != NULL) &&
                (s_svc_ctx.nvic_icer != NULL) &&
                (s_svc_ctx.rcc_apb1henr != NULL)) {
                s_fdcan_shutdown_obs(1u, s_svc_ctx.nvic_icer[0], s_svc_ctx.nvic_icer[1], *s_svc_ctx.rcc_apb1henr);
            }
#endif
            /* Step 2: Clear RCC_APB1HENR.FDCANEN (bit 8, RM0468 Rev 3 Sec 8.7.45 p.445) */
            if (s_svc_ctx.rcc_apb1henr != NULL) {
                *s_svc_ctx.rcc_apb1henr &= ~BSP_RCC_APB1HENR_FDCANEN_Msk;
            }
#if defined(KDI1_PLATFORM_TEST_HOOKS)
            if ((s_fdcan_shutdown_obs != NULL) &&
                (s_svc_ctx.nvic_icer != NULL) &&
                (s_svc_ctx.rcc_apb1henr != NULL)) {
                s_fdcan_shutdown_obs(2u, s_svc_ctx.nvic_icer[0], s_svc_ctx.nvic_icer[1], *s_svc_ctx.rcc_apb1henr);
            }
#endif
            st = BSP_SVC_OK;
        }
    } else if (id == (uint32_t)BSP_SVC_ID_LV_OUTPUT_VERIFY) {
        /* WP2-L6-01: GPIO_SM_0 read-back, safety_ctrl caller only, arg0 0/1.
         * BSP_SVC_OK_TRUE = match, BSP_SVC_OK = mismatch (WP2 treats only OK_TRUE as pass). */
        if ((caller_handle == NULL) || (caller_handle != s_svc_ctx.safety_ctrl_handle)) {
            st = BSP_SVC_ERR_CALLER;
        } else if (arg0 > 1u) {
            st = BSP_SVC_ERR_BAD_ARG;
        } else {
            st = bsp_pins_lv_output_verify_regs(s_svc_ctx.gpiod, arg0 == 1u) ?
                 BSP_SVC_OK_TRUE : BSP_SVC_OK;
        }
    } else if (is_eth_svc_id(id)) {
        if ((caller_handle == NULL) || (caller_handle != s_svc_ctx.eth_net_handle)) {
            st = BSP_SVC_ERR_CALLER;
        } else {
            st = BSP_SVC_OK;
        }
    } else {
        st = BSP_SVC_ERR_BAD_ID;
    }

    return st;
}

KDI1_PRIV_FUNC bsp_svc_status_t bsp_svc_dispatch(const void *caller_handle,
                                                 uint32_t id,
                                                 uint32_t arg0)
{
    return dispatch_internal(caller_handle, id, arg0, 0u, 0u, NULL);
}

/* L-26 R2 & L-27 §3-§4 (closes WP1-CD-02): Privileged C trap entry invoked by SVC_Handler.
 * Enforces P2-07 unconditionally via EXC_RETURN bit 2 == 0 (MSP/Handler mode reject).
 * Derives caller identity from xTaskGetCurrentTaskHandle().
 * Writes status -> frame[0] (r0), out_val -> frame[1] (r1); leaves frame[2..3] untouched. */
KDI1_PRIV_FUNC void bsp_svc_trap_dispatch(uint32_t *stacked_frame,
                                          uint8_t svc_imm,
                                          uint32_t exc_return)
{
    if (stacked_frame != NULL) {
        if ((exc_return & 0x00000004u) == 0u) {
            stacked_frame[0] = (uint32_t)BSP_SVC_ERR_CALLER;
            stacked_frame[1] = 0u;
        } else {
            const void *caller = xTaskGetCurrentTaskHandle();
            uint32_t out_val   = 0u;
            bsp_svc_status_t st = dispatch_internal(
                caller, (uint32_t)svc_imm,
                stacked_frame[0], stacked_frame[1], stacked_frame[2], &out_val);
            stacked_frame[0] = (uint32_t)st;
            stacked_frame[1] = out_val;
        }
    }
}

/* ================= UNPRIVILEGED TASK-SIDE THIN WRAPPERS (L-27 §1, §6) ================= */
/* Every function below lives in unprivileged .text (R13) and enters privileged mode ONLY
 * through the assembly svc #imm stubs in src/bsp_svc_stubs.S (host: bsp_svc_stubs_host.c). */

static bsp_svc_status_t trap_by_id(uint32_t raw_id,
                                   uint32_t a0,
                                   uint32_t a1,
                                   uint32_t a2,
                                   uint32_t *out)
{
    bsp_svc_status_t st = BSP_SVC_ERR_BAD_ID;

    switch (raw_id) {
        case (uint32_t)BSP_SVC_ID_LV_OUTPUT_SET:
            st = bsp_svc_trap_lv_output_set(a0, a1, a2, out);
            break;
        case (uint32_t)BSP_SVC_ID_IWDG_REFRESH:
            st = bsp_svc_trap_iwdg_refresh(a0, a1, a2, out);
            break;
        case (uint32_t)BSP_SVC_ID_PD2_CAN_STB:
            st = bsp_svc_trap_pd2_can_stb(a0, a1, a2, out);
            break;
        case (uint32_t)BSP_SVC_ID_PD2_CAN_STB_GET:
            st = bsp_svc_trap_pd2_can_stb_get(a0, a1, a2, out);
            break;
        case (uint32_t)BSP_SVC_ID_LED_SET:
            st = bsp_svc_trap_led_set(a0, a1, a2, out);
            break;
        case (uint32_t)BSP_SVC_ID_STATUS_IN_GET:
            st = bsp_svc_trap_status_in_get(a0, a1, a2, out);
            break;
        case (uint32_t)BSP_SVC_ID_RESET_REASON_GET:
            st = bsp_svc_trap_reset_reason_get(a0, a1, a2, out);
            break;
        case (uint32_t)BSP_SVC_ID_SUPERVISION_CHECKIN_SAFETY:
            st = bsp_svc_trap_supervision_checkin_safety(a0, a1, a2, out);
            break;
        case (uint32_t)BSP_SVC_ID_SUPERVISION_CHECKIN_QM:
            st = bsp_svc_trap_supervision_checkin_qm(a0, a1, a2, out);
            break;
        case (uint32_t)BSP_SVC_ID_FDCAN_SHUTDOWN:
            st = bsp_svc_trap_fdcan_shutdown(a0, a1, a2, out);
            break;
        case (uint32_t)BSP_SVC_ID_LV_OUTPUT_VERIFY:
            st = bsp_svc_trap_lv_output_verify(a0, a1, a2, out);
            break;
        case (uint32_t)BSP_SVC_ID_ETH_MDIO_READ:
            st = bsp_svc_trap_eth_mdio_read(a0, a1, a2, out);
            break;
        case (uint32_t)BSP_SVC_ID_ETH_MDIO_WRITE:
            st = bsp_svc_trap_eth_mdio_write(a0, a1, a2, out);
            break;
        case (uint32_t)BSP_SVC_ID_ETH_PHY_RST_ASSERT:
            st = bsp_svc_trap_eth_phy_rst_assert(a0, a1, a2, out);
            break;
        case (uint32_t)BSP_SVC_ID_ETH_PHY_RST_RELEASE:
            st = bsp_svc_trap_eth_phy_rst_release(a0, a1, a2, out);
            break;
        case (uint32_t)BSP_SVC_ID_ETH_PHY_RST_IS_REL:
            st = bsp_svc_trap_eth_phy_rst_is_rel(a0, a1, a2, out);
            break;
        case (uint32_t)BSP_SVC_ID_ETH_MAC_READ:
            st = bsp_svc_trap_eth_mac_read(a0, a1, a2, out);
            break;
        case (uint32_t)BSP_SVC_ID_ETH_MAC_WRITE:
            st = bsp_svc_trap_eth_mac_write(a0, a1, a2, out);
            break;
        case (uint32_t)BSP_SVC_ID_ETH_DMA_DESC_READ:
            st = bsp_svc_trap_eth_dma_desc_read(a0, a1, a2, out);
            break;
        case (uint32_t)BSP_SVC_ID_ETH_DMA_DESC_WRITE:
            st = bsp_svc_trap_eth_dma_desc_write(a0, a1, a2, out);
            break;
        case (uint32_t)BSP_SVC_ID_ETH_INT_FLAG_TAKE:
            st = bsp_svc_trap_eth_int_flag_take(a0, a1, a2, out);
            break;
        default:
            st = BSP_SVC_ERR_BAD_ID;
            break;
    }
    return st;
}

bsp_svc_status_t bsp_svc_call(bsp_svc_id_t id, uint32_t arg0)
{
    return trap_by_id((uint32_t)id, arg0, 0u, 0u, NULL);
}

bsp_svc_status_t bsp_svc_read_u32(bsp_svc_id_t id, uint32_t arg0, uint32_t *out_val)
{
    bsp_svc_status_t st = BSP_SVC_ERR_BAD_ARG;

    if (out_val != NULL) {
        st = trap_by_id((uint32_t)id, arg0, 0u, 0u, out_val);
    }
    return st;
}

void bsp_fdcan_shutdown(void)
{
    (void)bsp_svc_trap_fdcan_shutdown(0u, 0u, 0u, NULL);
}

bsp_svc_status_t bsp_led_set(bsp_led_t led, bool on)
{
    bsp_svc_status_t st = BSP_SVC_ERR_BAD_ARG;

    if ((uint32_t)led <= (uint32_t)BSP_LED_CAN_ACT) {
        uint32_t arg = ((uint32_t)led << 1u) | (on ? 1u : 0u);
        st = bsp_svc_trap_led_set(arg, 0u, 0u, NULL);
    }
    return st;
}

bsp_svc_status_t bsp_status_in_get(bsp_status_in_t pin, bool *level)
{
    bsp_svc_status_t st = BSP_SVC_ERR_BAD_ARG;

    if ((level != NULL) && ((uint32_t)pin <= (uint32_t)BSP_STATUS_IN_EXT_GPIO_2)) {
        bsp_svc_status_t raw_st = bsp_svc_trap_status_in_get((uint32_t)pin, 0u, 0u, NULL);
        if ((raw_st == BSP_SVC_OK) || (raw_st == BSP_SVC_OK_TRUE)) {
            *level = (raw_st == BSP_SVC_OK_TRUE);
            st = BSP_SVC_OK;
        } else {
            st = raw_st;
        }
    }
    return st;
}

bsp_svc_status_t bsp_svc_supervision_checkin_safety(uint32_t slot_token,
                                                    uint32_t seq,
                                                    uint32_t now_ms,
                                                    uint32_t *out_sup_status)
{
    return bsp_svc_trap_supervision_checkin_safety(slot_token, seq, now_ms, out_sup_status);
}

bsp_svc_status_t bsp_svc_supervision_checkin_qm(uint32_t qm_task_id,
                                                uint32_t seq,
                                                uint32_t now_ms,
                                                uint32_t *out_sup_status)
{
    return bsp_svc_trap_supervision_checkin_qm(qm_task_id, seq, now_ms, out_sup_status);
}

bsp_svc_status_t bsp_svc_authorize_eth(uint32_t raw_svc_id)
{
    return trap_by_id(raw_svc_id, 0u, 0u, 0u, NULL);
}

bool bsp_pd2_set_standby(bool standby)
{
    uint32_t arg = standby ? 1u : 0u;
    return (bsp_svc_trap_pd2_can_stb(arg, 0u, 0u, NULL) == BSP_SVC_OK);
}

bool bsp_pd2_is_standby(void)
{
    bsp_svc_status_t st = bsp_svc_trap_pd2_can_stb_get(0u, 0u, 0u, NULL);
    return (st != BSP_SVC_OK);
}
