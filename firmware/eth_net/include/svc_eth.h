/*
 * KDI-1 WP5 Ethernet - link bring-up service and eth_net task API (Phase B)
 *
 * eth_net: priority 3 (OSAL_PRIO_ETH_NET), 1024 words stack, QM, unprivileged
 * (architecture v1.5 Section 3; contract eth_if.h).
 * v1 scope: link bring-up only; lwIP not started (architecture v1.5 Section 8).
 * No LV enable or inverter control authority (D5, D7).
 *
 * Requests from the service task (eth_if_set_role, eth_if_phy_read_reg,
 * eth_if_phy_read_mmd) are marshalled to eth_net through a static OSAL queue and
 * executed in eth_net context, where all MDIO runs (architecture v1.5 Section 4).
 */
#ifndef KDI1_SVC_ETH_H
#define KDI1_SVC_ETH_H

#include <stdbool.h>
#include <stdint.h>

#include "eth_if.h"
#include "eth_bsp_if.h"
#include "drv_dp83tc812.h"
#include "drv_eth_mac.h"

#define SVC_ETH_TASK_STACK_WORDS    (1024u)
#define SVC_ETH_POLL_PERIOD_MS      (100u)  /* design choice, UNVERIFIED against QM 1000 ms deadline */
#define SVC_ETH_REQUEST_QUEUE_DEPTH (4u)
#define SVC_ETH_SNAPSHOT_MAX_TRIES  (3u)    /* bounded snapshot retry */
/* Bounded waits for the request path. Design choices, UNVERIFIED on target. */
#define SVC_ETH_CLIENT_LOCK_MS      (50u)
#define SVC_ETH_REQUEST_TIMEOUT_MS  (250u)  /* > 2 poll periods */
#define SVC_ETH_RESPONSE_QUEUE_DEPTH (1u)   /* WP5-01: 1-deep response queue */
#define SVC_ETH_RESPONSE_MAX_POLLS  (300u)  /* bounded receive loop (>= timeout in ticks) */
/* WP5-04: maximum MDIO hook calls per svc_eth_step. Worst case is 31
 * (bring-up 12, INT_N 1, link 2, 4 requests x 4). See design note. */
#define SVC_ETH_STEP_MDIO_BUDGET    (32u)

typedef enum {
    SVC_ETH_REQ_SET_ROLE = 0u,
    SVC_ETH_REQ_READ_REG = 1u,
    SVC_ETH_REQ_READ_MMD = 2u
} svc_eth_req_kind_t;

/* Request from the service task to eth_net (contract: "via eth_net queue/request"). */
typedef struct {
    svc_eth_req_kind_t kind;
    uint32_t           id;
    eth_role_t         role;
    uint8_t            devad;
    uint8_t            reg;
    uint16_t           mmd_reg;
} svc_eth_request_t;

/* Response from eth_net to the service task (WP5-01). */
typedef struct {
    uint32_t        req_id;
    eth_if_status_t status;
    uint16_t        value;
} svc_eth_response_t;

eth_if_status_t svc_eth_init(const eth_bsp_if_t *bsp, uint8_t phy_addr);
void            svc_eth_task(void *arg);
eth_if_status_t svc_eth_step(void);
bool            svc_eth_is_initialised(void);

/* PB1 ETH_PHY_INT_N / EXTI1 handler hook for the privileged ISR: sets a flag only.
 * Safe to call before svc_eth_init. No MDIO in ISR context. */
void            svc_eth_int_isr(void);

/* Implemented by WP5 for the frozen contract eth_if.h:
 *   eth_if_get_snapshot, eth_if_set_role, eth_if_phy_read_reg,
 *   eth_if_phy_read_mmd, eth_if_publish_telemetry. */

#endif /* KDI1_SVC_ETH_H */
