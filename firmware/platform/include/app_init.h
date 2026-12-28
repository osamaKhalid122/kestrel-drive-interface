#ifndef KDI1_APP_INIT_H
#define KDI1_APP_INIT_H

#include <stdbool.h>
#include <stdint.h>
#include "bsp_config_block.h"
#include "eth_bsp_if.h"

/*
 * KDI-1 WP1 Phase 2 Composition Root (Lead rulings: ask-uzr6vj, ask-d55rod, Option A + Systemic Init)
 *
 * Sole production caller for EVERY WP init entry point in strict defined pre-scheduler order:
 *   1. safety_ctrl_init(cfg->safety_cfg)                  [WP2]
 *   2. vbat_init(cfg->flash_cfg) + drv_adc_init()         [WP3]
 *   3. can_inv_init(cfg->flash_cfg, cfg->flash_cfg_crc_ok)[WP4 — failure does NOT block scheduler]
 *   4. svc_eth_init(cfg->eth_bsp, cfg->eth_phy_addr)      [WP5 QM]
 *   5. service_port_init(cfg->service_timeout_ms)
 *      + service_cmds_register_all()                      [WP6 QM]
 *   6. supervision_init(cfg->sup_cfg, cfg->init_now_ms)   [WP7 safety — failure aborts]
 *   7. Create 5 static FreeRTOS-MPU tasks                 [failure aborts]
 *   8. Register 3 safety tasks with supervision           [failure aborts]
 *   9. Bind 3 supervision handles (safety/can/monitor)    [failure aborts]
 *  10. Seal MPU R9 (.kdi1_supervision_priv Priv RW -> RO) [failure aborts, SAFE_OFF]
 *  11. Start scheduler (app_init_platform_start_scheduler)
 */

typedef enum {
    APP_INIT_OK                   = 0u,
    APP_INIT_ERR_PARAM            = 1u,
    APP_INIT_ERR_TASK_CREATE      = 2u,
    APP_INIT_ERR_REGISTER         = 3u,
    APP_INIT_ERR_BIND             = 4u,
    APP_INIT_ERR_SCHEDULER        = 5u,
    APP_INIT_ERR_SUPERVISION_INIT = 6u,
    APP_INIT_ERR_MPU_SEAL         = 7u,
    APP_INIT_ERR_ALREADY_STARTED  = 8u
} app_init_status_t;

typedef struct {
    void                           *safety_ctrl_arg;
    void                           *can_inv_arg;
    void                           *monitor_arg;
    void                           *eth_net_arg;
    void                           *service_arg;
    const void                     *safety_cfg;
    const bsp_flash_cfg_block_t    *flash_cfg;
    bool                            flash_cfg_crc_valid;
    const eth_bsp_if_t             *eth_bsp;
    uint8_t                         eth_phy_addr;
    uint32_t                        service_timeout_ms;
    const void                     *sup_cfg;
    uint32_t                        init_now_ms;
} app_init_cfg_t;

app_init_status_t app_init_run(const app_init_cfg_t *cfg);

#endif /* KDI1_APP_INIT_H */
