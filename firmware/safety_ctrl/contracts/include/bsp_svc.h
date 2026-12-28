#ifndef KDI1_BSP_SVC_H
#define KDI1_BSP_SVC_H

#include <stdint.h>

/*
 * Minimal WP1 FreeRTOS-MPU Privileged SVC Gateway contract for WP2 safety_ctrl
 * (Lead rulings ask-rnbx5r / ask-kdk6b5; canonical definition in WP1 include/bsp_svc.h).
 * Shares include guard KDI1_BSP_SVC_H so WP1's header takes precedence at integration.
 */
typedef enum {
    BSP_SVC_ID_LV_OUTPUT_SET    = 0xC0u, /* arg0: 0=OFF, 1=ON (safety_ctrl only) */
    BSP_SVC_ID_LV_OUTPUT_VERIFY = 0xCAu  /* arg0: 0=exp OFF, 1=exp ON; returns OK_TRUE/OK (safety_ctrl only) */
} bsp_svc_id_t;

typedef enum {
    BSP_SVC_OK          = 0u,
    BSP_SVC_ERR_CALLER  = 1u,
    BSP_SVC_ERR_BAD_ID  = 2u,
    BSP_SVC_ERR_BAD_ARG = 3u,
    BSP_SVC_OK_TRUE     = 4u
} bsp_svc_status_t;

bsp_svc_status_t bsp_svc_call(bsp_svc_id_t id, uint32_t arg0);

#endif /* KDI1_BSP_SVC_H */
