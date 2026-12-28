#include "app_init.h"
#include "app_init_deps.h"
#include "bsp_config.h"
#include "osal.h"
#include <stddef.h>

/*
 * KDI-1 WP1 Phase 2 Composition Root — Single Production Caller for All WP Init Entry Points
 *
 * Strict defined pre-scheduler order:
 *   1. safety_ctrl_init                       (WP2)
 *   2. vbat_init + drv_adc_init               (WP3)
 *   3. can_inv_init                           (WP4 — Option A: failure latches CAN; scheduler STILL starts)
 *   4. svc_eth_init                           (WP5 QM — non-blocking for safety scheduler)
 *   5. service_port_init + service_cmds_register_all (WP6 QM — non-blocking)
 *   6. supervision_init                       (WP7 safety — failure aborts before scheduler)
 *   7. Create 5 static FreeRTOS-MPU tasks     (failure aborts)
 *   8. Register 3 safety tasks w/ supervision (failure aborts)
 *   9. Bind 3 supervision handles             (failure aborts)
 *  10. Seal MPU R15 .kdi1_supervision_priv    (failure aborts, SAFE_OFF)
 *  11. Start scheduler
 */

#define APP_INIT_TASK_COUNT (5u)

KDI1_PRIV_FUNC app_init_status_t app_init_run(const app_init_cfg_t *cfg)
{
    app_init_status_t st = APP_INIT_ERR_PARAM;

    if (osal_scheduler_started()) {
        st = APP_INIT_ERR_ALREADY_STARTED;
    } else if (cfg != NULL) {
        /* Step 1: WP2 safety_ctrl init (SAFE_OFF default) */
        safety_ctrl_init(cfg->safety_cfg);

        /* Step 2: WP3 vbat init + ADC/TIM6 start (privileged pre-scheduler) */
        (void)vbat_init(cfg->flash_cfg);
        (void)drv_adc_init();

        /* Step 3: WP4 can_inv_init (Option A: owns drv_fdcan_hw_init & fault latch;
         * if it fails, can_inv stays latched and safety_ctrl stays SAFE_OFF — scheduler STILL starts) */
        (void)can_inv_init(cfg->flash_cfg, cfg->flash_cfg_crc_valid);

        /* Step 4: WP5 eth_net init (QM; failure does not block safety scheduler) */
        (void)svc_eth_init(cfg->eth_bsp, cfg->eth_phy_addr);

        /* Step 5: WP6 service port init + command registration (QM; non-blocking) */
        (void)service_port_init(cfg->service_timeout_ms);
        (void)service_cmds_register_all();

        /* Step 6: WP7 supervision init (safety-critical; failure aborts before scheduler) */
        if (supervision_init(cfg->sup_cfg, cfg->init_now_ms) != SUPERVISION_OK) {
            st = APP_INIT_ERR_SUPERVISION_INIT;
        } else {
            /* Step 7: Create all 5 static FreeRTOS-MPU tasks */
            static uint32_t            s_stack_safety[512];
            static uint32_t            s_stack_can[512];
            static uint32_t            s_stack_monitor[512];
            static uint32_t            s_stack_eth[1024];
            static uint32_t            s_stack_service[512];
            static osal_task_storage_t s_tcb_storage[APP_INIT_TASK_COUNT];
            const osal_task_cfg_t task_cfgs[APP_INIT_TASK_COUNT] = {
                { "safety_ctrl", safety_ctrl_task,         cfg->safety_ctrl_arg, s_stack_safety,  &s_tcb_storage[0], 512u,  OSAL_PRIO_SAFETY_CTRL, false },
                { "can_inv",     can_inv_task,             cfg->can_inv_arg,     s_stack_can,     &s_tcb_storage[1], 512u,  OSAL_PRIO_CAN_INV,     false },
                { "monitor",     supervision_monitor_task, cfg->monitor_arg,     s_stack_monitor, &s_tcb_storage[2], 512u,  OSAL_PRIO_MONITOR,     false },
                { "eth_net",     svc_eth_task,             cfg->eth_net_arg,     s_stack_eth,     &s_tcb_storage[3], 1024u, OSAL_PRIO_ETH_NET,     false },
                { "service",     service_task_entry,       cfg->service_arg,     s_stack_service, &s_tcb_storage[4], 512u,  OSAL_PRIO_SERVICE,     false }
            };
            osal_task_handle_t handles[APP_INIT_TASK_COUNT];
            st = APP_INIT_OK;

            for (uint32_t i = 0u; i < APP_INIT_TASK_COUNT; i++) {
                if (osal_task_create_static(&task_cfgs[i], &handles[i]) != OSAL_OK) {
                    st = APP_INIT_ERR_TASK_CREATE;
                    break;
                }
            }

            if (st == APP_INIT_OK) {
                /* Step 8: Register 3 safety tasks with supervision BEFORE scheduler start */
                supervision_handle_t sup_handles[3];
                const supervision_safety_task_id_t ids[3] = {
                    SUPERVISION_SAFETY_TASK_SAFETY_CTRL,
                    SUPERVISION_SAFETY_TASK_CAN_INV,
                    SUPERVISION_SAFETY_TASK_MONITOR
                };
                for (uint32_t i = 0u; i < 3u; i++) {
                    if (supervision_register_safety_task(ids[i], handles[i], &sup_handles[i]) != SUPERVISION_OK) {
                        st = APP_INIT_ERR_REGISTER;
                        break;
                    }
                }

                if (st == APP_INIT_OK) {
                    /* Step 9: Bind each opaque handle into its owning safety task ONCE */
                    if ((safety_ctrl_bind_supervision_handle(sup_handles[0]) != SAFETY_BIND_OK) ||
                        (can_inv_bind_supervision_handle(&sup_handles[1]) != CAN_INV_BIND_OK) ||
                        (supervision_bind_monitor_handle(&sup_handles[2]) != SUPERVISION_OK)) {
                        st = APP_INIT_ERR_BIND;
                    } else if (!app_init_platform_seal_supervision_priv()) {
                        /* Step 10 (WP1-P2-01): R15 seal failed -> abort before scheduler (SAFE_OFF) */
                        st = APP_INIT_ERR_MPU_SEAL;
                    } else {
                        /* Step 11: Start scheduler ONLY after all inits, tasks, reg, binds & R15 seal */
                        if (app_init_platform_start_scheduler() != 0) {
                            st = APP_INIT_ERR_SCHEDULER;
                        }
                    }
                }
            }
        }
    } else {
        /* MISRA C:2012 Rule 15.7 (WP1-P2D-01): explicit safe-off abort when cfg == NULL */
        st = APP_INIT_ERR_PARAM;
    }
    return st;
}
