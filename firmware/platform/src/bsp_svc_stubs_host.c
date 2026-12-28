/*
 * KDI-1 WP1 Platform - Host SVC Trap Stubs (Lead Ruling L-27)
 *
 * Host-only mirror of src/bsp_svc_stubs.S. Drives the exact same
 * bsp_svc_trap_dispatch() frame ABI (frame[0]=status, frame[1]=out_val)
 * using EXC_RETURN = 0xFFFFFFFD (PSP / unprivileged thread mode) or
 * 0xFFFFFFF1 (MSP / handler mode when bsp_svc_set_isr_context(true) is active).
 */
#include "bsp_svc.h"
#include <stddef.h>
#include <stdint.h>

#if defined(BUILD_PROFILE_RELEASE) && (defined(KDI1_TEST_HOOKS) || defined(KDI1_PLATFORM_TEST_HOOKS))
#error "WP1-P2-06: Test hooks forbidden in BUILD_PROFILE_RELEASE"
#endif

#if !defined(PLATFORM_TARGET_STM32H7)

static bool s_host_isr_ctx = false;

void bsp_svc_set_isr_context(bool in_isr)
{
    s_host_isr_ctx = in_isr;
}

static bsp_svc_status_t host_svc_trampoline(uint8_t svc_imm,
                                            uint32_t a0,
                                            uint32_t a1,
                                            uint32_t a2,
                                            uint32_t *out)
{
    uint32_t frame[8] = { a0, a1, a2, 0u, 0u, 0u, 0u, 0u };
    uint32_t exc_ret  = s_host_isr_ctx ? 0xFFFFFFF1u : 0xFFFFFFFDu;

    bsp_svc_trap_dispatch(frame, svc_imm, exc_ret);
    if (out != NULL) {
        *out = frame[1];
    }
    return (bsp_svc_status_t)frame[0];
}

bsp_svc_status_t bsp_svc_trap_lv_output_set(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t *out)
{ return host_svc_trampoline((uint8_t)BSP_SVC_ID_LV_OUTPUT_SET, a0, a1, a2, out); }

bsp_svc_status_t bsp_svc_trap_iwdg_refresh(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t *out)
{ return host_svc_trampoline((uint8_t)BSP_SVC_ID_IWDG_REFRESH, a0, a1, a2, out); }

bsp_svc_status_t bsp_svc_trap_pd2_can_stb(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t *out)
{ return host_svc_trampoline((uint8_t)BSP_SVC_ID_PD2_CAN_STB, a0, a1, a2, out); }

bsp_svc_status_t bsp_svc_trap_pd2_can_stb_get(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t *out)
{ return host_svc_trampoline((uint8_t)BSP_SVC_ID_PD2_CAN_STB_GET, a0, a1, a2, out); }

bsp_svc_status_t bsp_svc_trap_led_set(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t *out)
{ return host_svc_trampoline((uint8_t)BSP_SVC_ID_LED_SET, a0, a1, a2, out); }

bsp_svc_status_t bsp_svc_trap_status_in_get(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t *out)
{ return host_svc_trampoline((uint8_t)BSP_SVC_ID_STATUS_IN_GET, a0, a1, a2, out); }

bsp_svc_status_t bsp_svc_trap_reset_reason_get(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t *out)
{ return host_svc_trampoline((uint8_t)BSP_SVC_ID_RESET_REASON_GET, a0, a1, a2, out); }

bsp_svc_status_t bsp_svc_trap_supervision_checkin_safety(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t *out)
{ return host_svc_trampoline((uint8_t)BSP_SVC_ID_SUPERVISION_CHECKIN_SAFETY, a0, a1, a2, out); }

bsp_svc_status_t bsp_svc_trap_supervision_checkin_qm(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t *out)
{ return host_svc_trampoline((uint8_t)BSP_SVC_ID_SUPERVISION_CHECKIN_QM, a0, a1, a2, out); }

bsp_svc_status_t bsp_svc_trap_fdcan_shutdown(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t *out)
{ return host_svc_trampoline((uint8_t)BSP_SVC_ID_FDCAN_SHUTDOWN, a0, a1, a2, out); }

bsp_svc_status_t bsp_svc_trap_lv_output_verify(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t *out)
{ return host_svc_trampoline((uint8_t)BSP_SVC_ID_LV_OUTPUT_VERIFY, a0, a1, a2, out); }

bsp_svc_status_t bsp_svc_trap_eth_mdio_read(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t *out)
{ return host_svc_trampoline((uint8_t)BSP_SVC_ID_ETH_MDIO_READ, a0, a1, a2, out); }

bsp_svc_status_t bsp_svc_trap_eth_mdio_write(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t *out)
{ return host_svc_trampoline((uint8_t)BSP_SVC_ID_ETH_MDIO_WRITE, a0, a1, a2, out); }

bsp_svc_status_t bsp_svc_trap_eth_phy_rst_assert(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t *out)
{ return host_svc_trampoline((uint8_t)BSP_SVC_ID_ETH_PHY_RST_ASSERT, a0, a1, a2, out); }

bsp_svc_status_t bsp_svc_trap_eth_phy_rst_release(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t *out)
{ return host_svc_trampoline((uint8_t)BSP_SVC_ID_ETH_PHY_RST_RELEASE, a0, a1, a2, out); }

bsp_svc_status_t bsp_svc_trap_eth_phy_rst_is_rel(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t *out)
{ return host_svc_trampoline((uint8_t)BSP_SVC_ID_ETH_PHY_RST_IS_REL, a0, a1, a2, out); }

bsp_svc_status_t bsp_svc_trap_eth_mac_read(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t *out)
{ return host_svc_trampoline((uint8_t)BSP_SVC_ID_ETH_MAC_READ, a0, a1, a2, out); }

bsp_svc_status_t bsp_svc_trap_eth_mac_write(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t *out)
{ return host_svc_trampoline((uint8_t)BSP_SVC_ID_ETH_MAC_WRITE, a0, a1, a2, out); }

bsp_svc_status_t bsp_svc_trap_eth_dma_desc_read(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t *out)
{ return host_svc_trampoline((uint8_t)BSP_SVC_ID_ETH_DMA_DESC_READ, a0, a1, a2, out); }

bsp_svc_status_t bsp_svc_trap_eth_dma_desc_write(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t *out)
{ return host_svc_trampoline((uint8_t)BSP_SVC_ID_ETH_DMA_DESC_WRITE, a0, a1, a2, out); }

bsp_svc_status_t bsp_svc_trap_eth_int_flag_take(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t *out)
{ return host_svc_trampoline((uint8_t)BSP_SVC_ID_ETH_INT_FLAG_TAKE, a0, a1, a2, out); }

#endif /* !PLATFORM_TARGET_STM32H7 */
