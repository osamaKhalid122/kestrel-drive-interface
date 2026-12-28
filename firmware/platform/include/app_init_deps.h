#ifndef KDI1_APP_INIT_DEPS_H
#define KDI1_APP_INIT_DEPS_H

#include <stdbool.h>
#include <stdint.h>
#include "bsp_config_block.h"
#include "can_inv_if.h"
#include "eth_bsp_if.h"
#include "eth_if.h"
#include "osal.h"
#include "service_port_if.h"
#include "supervision_if.h"

/*
 * KDI-1 WP1 Phase 2 Composition-Root External Symbol Declarations (Systemic Init-Order)
 *
 * Verified against real WP2..WP7 headers:
 *   - WP2 safety_ctrl/include/safety_ctrl.h:169-171
 *   - WP3 vbat/include/vbat.h:87 & vbat/include/drv_adc.h:155
 *   - WP4 can_inv/include/can_inv_core.h:61, 114, 117 (can_inv_init replaces direct drv_fdcan_hw_init)
 *   - WP5 eth_net/include/svc_eth.h:60-61
 *   - WP6 contracts/include/service_port_if.h:117 & service/include/service_cmds.h:29
 *   - WP7 supervision/include/supervision_app.h:115, 126, 162
 */

#ifndef SAFETY_CTRL_H
typedef enum {
    SAFETY_BIND_OK                = 0u,
    SAFETY_BIND_ERR_INVALID_HANDLE = 1u,
    SAFETY_BIND_ERR_ALREADY_BOUND = 2u,
    SAFETY_BIND_ERR_POST_SCHEDULER = 3u
} safety_bind_status_t;
#endif

#ifndef KDI1_CAN_INV_CORE_H
typedef enum {
    CAN_INV_BIND_OK               = 0u,
    CAN_INV_BIND_ERR_NULL         = 1u,
    CAN_INV_BIND_ERR_INVALID      = 2u,
    CAN_INV_BIND_ERR_ALREADY_BOUND = 3u,
    CAN_INV_BIND_ERR_POST_SCHEDULER = 4u
} can_inv_bind_status_t;
#endif

/* WP2 safety_ctrl */
void                 safety_ctrl_init(const void *cfg);
safety_bind_status_t safety_ctrl_bind_supervision_handle(supervision_handle_t handle);
void                 safety_ctrl_task(void *arg);

/* WP3 vbat */
bool vbat_init(const bsp_flash_cfg_block_t *cfg);
bool drv_adc_init(void);

/* WP4 can_inv (Option A: can_inv_init owns drv_fdcan_hw_init and fault latch) */
can_inv_status_t      can_inv_init(const bsp_flash_cfg_block_t *cfg, bool cfg_crc_valid);
can_inv_bind_status_t can_inv_bind_supervision_handle(const supervision_handle_t *handle);
void                  can_inv_task(void *arg);

/* WP5 eth_net */
eth_if_status_t svc_eth_init(const eth_bsp_if_t *bsp, uint8_t phy_addr);
void            svc_eth_task(void *arg);

/* WP6 service */
service_port_status_t service_cmds_register_all(void);
void                  service_task_entry(void *arg);

/* WP7 supervision */
supervision_status_t supervision_init(const void *cfg, uint32_t now_ms);
supervision_status_t supervision_bind_monitor_handle(const supervision_handle_t *handle);
void                 supervision_monitor_task(void *arg);

/* WP1 platform hooks */
bool    app_init_platform_seal_supervision_priv(void);
int32_t app_init_platform_start_scheduler(void);

#endif /* KDI1_APP_INIT_DEPS_H */
