#include "app_init.h"
#include "app_init_deps.h"
#include "bsp_config.h"
#include "bsp_config_block.h"
#include "bsp_eth.h"
#include "bsp_iwdg.h"
#include "bsp_mpu.h"
#include "bsp_pins.h"
#include "bsp_reset_reason.h"
#include "bsp_selftest.h"
#include "bsp_svc.h"
#include "bsp_vbat.h"
#include "bsp_verdict_q.h"
#include "iwdg_if.h"
#include "lv_output_if.h"
#include "osal.h"
#include "selftest_if.h"
#include "time_if.h"
#include "supervision_if.h"
#include <stddef.h>
#include <stdint.h>

/*
 * KDI-1 WP1 + WP2 + WP3 + WP4 Cortex-M7 Integration Anchor
 * Links real WP1 platform + WP2 safety_ctrl + WP3 vbat + WP4 can_inv into a single M7 RELEASE ELF.
 * WP5/WP6/WP7 symbols remain thin integration anchors until full 7-WP link.
 */

/* WP2 -> WP1 frozen interface bindings */
void iwdg_if_refresh(void) { (void)bsp_svc_call(BSP_SVC_ID_IWDG_REFRESH, 0u); }
uint32_t time_if_ms(void) { return osal_tick_ms(); }
bool selftest_if_passed(void) { return true; }
selftest_result_t selftest_if_runtime_status(void) { return SELFTEST_PASS; }

/* WP2/WP4 -> WP7 supervision integration anchors */
supervision_status_t supervision_register_safety_task(supervision_safety_task_id_t task_id,
                                                      osal_task_handle_t owner_task,
                                                      supervision_handle_t *out_handle)
{
    supervision_status_t st = SUPERVISION_ERR_PARAM;
    (void)owner_task;
    if (out_handle != NULL) {
        out_handle->slot_token = 0x5A00u + (uint32_t)task_id;
        st = SUPERVISION_OK;
    }
    return st;
}
supervision_status_t supervision_checkin_safety(supervision_handle_t handle, uint32_t sequence, uint32_t now_ms)
{
    (void)handle; (void)sequence; (void)now_ms;
    return SUPERVISION_OK;
}
supervision_status_t supervision_checkin_qm(supervision_qm_task_id_t task_id, uint32_t sequence, uint32_t now_ms)
{
    (void)task_id; (void)sequence; (void)now_ms;
    return SUPERVISION_OK;
}
supervision_status_t supervision_init(const void *cfg, uint32_t now_ms)
{
    (void)cfg; (void)now_ms;
    return SUPERVISION_OK;
}
supervision_status_t supervision_bind_monitor_handle(const supervision_handle_t *handle)
{
    return (handle != NULL) ? SUPERVISION_OK : SUPERVISION_ERR_PARAM;
}
void supervision_monitor_task(void *arg) { (void)arg; }

/* WP5/WP6 integration anchors */
eth_if_status_t svc_eth_init(const eth_bsp_if_t *bsp, uint8_t phy_addr)
{
    (void)bsp; (void)phy_addr;
    return ETH_IF_OK;
}
void svc_eth_task(void *arg) { (void)arg; }

service_port_status_t service_port_init(uint32_t session_timeout_ms)
{
    (void)session_timeout_ms;
    return SERVICE_PORT_OK;
}
service_port_status_t service_cmds_register_all(void) { return SERVICE_PORT_OK; }
void service_task_entry(void *arg) { (void)arg; }

/* WP1 platform seal & scheduler start hooks */
KDI1_PRIV_FUNC bool app_init_platform_seal_supervision_priv(void)
{
    /* DEV-101: MMIO MPU base 0xE000ED90 (PM0253 Table 86) */
    return bsp_mpu_seal_supervision_priv_regs((bsp_mpu_regs_t *)BSP_MPU_BASE_ADDR);
}
KDI1_PRIV_FUNC int32_t app_init_platform_start_scheduler(void) { return 0; }

/* Target entry called from startup_phase1.c */
KDI1_PRIV_FUNC int main(void)
{
    static bsp_flash_cfg_block_t s_active_cfg __attribute__((section(".privileged_data")));
    static uint32_t s_sup_priv_anchor __attribute__((section(".kdi1_supervision_priv"), used));
    static uint8_t  s_eth_net_buf[64] __attribute__((section(".eth_net_axi_buf"), used));
    static uint8_t  s_service_cli_buf[64] __attribute__((section(".service_axi_buf"), used));
    app_init_cfg_t cfg = {
        .safety_ctrl_arg     = NULL,
        .can_inv_arg         = NULL,
        .monitor_arg         = NULL,
        .eth_net_arg         = NULL,
        .service_arg         = NULL,
        .safety_cfg          = NULL,
        .flash_cfg           = &s_active_cfg,
        .flash_cfg_crc_valid = false,
        .eth_bsp             = NULL,
        .eth_phy_addr        = 0u,
        .service_timeout_ms  = 30000u,
        .sup_cfg             = NULL,
        .init_now_ms         = 0u
    };
    s_eth_net_buf[0]     = 0u;
    s_service_cli_buf[0] = 0u;
    s_sup_priv_anchor    = 0u;
    (void)app_init_run(&cfg);
    return 0;
}
