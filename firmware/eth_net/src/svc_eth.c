#if defined(ETH_NET_HOST_TEST) && defined(BUILD_PROFILE_RELEASE)
#error "ETH_NET_HOST_TEST hooks must not be compiled in a RELEASE build"
#endif
#include "svc_eth.h"

#include <stddef.h>

#include "osal.h"
#include "supervision_if.h"

_Static_assert(SVC_ETH_TASK_STACK_WORDS == 1024u, "eth_net stack 1024 words (arch Section 3)");
_Static_assert(SVC_ETH_REQUEST_QUEUE_DEPTH == 4u, "request queue depth");
_Static_assert(((int)SVC_ETH_REQ_SET_ROLE == 0) && ((int)SVC_ETH_REQ_READ_REG == 1) &&
               ((int)SVC_ETH_REQ_READ_MMD == 2), "request kinds");
_Static_assert(sizeof(svc_eth_request_t) <= 16u, "request fits queue item");

/* Link bring-up service and the eth_if.h implementation (Phase B). */

/* Unprivileged eth_net data: placed in a WP5-owned AXI section that WP1 must map
 * into an MPU-aligned sub-region granted through an eth_net task slot (R11-R15).
 * Integration request IR-WP5-03. Snapshot readers need read access. */
#if defined(ETH_NET_TARGET_STM32H7)
#define ETH_NET_DATA_SECTION __attribute__((section(".kdi1_eth_net_data"), aligned(4)))
#else
#define ETH_NET_DATA_SECTION
#endif

typedef struct {
    dp83tc812_t phy;
    eth_mac_t   mac;
    const eth_bsp_if_t *bsp;
    bool        initialised;
    bool        bringup_done;
    bool        irq_enabled;
    uint32_t    checkin_seq;
    uint32_t    last_wake_ms;
    eth_link_state_t last_link;
    uint32_t    link_up_count;
    uint32_t    link_down_count;
    uint32_t    mdio_ops_left;
    uint32_t    mdio_budget_hits;
} svc_eth_ctx_t;

/* WP5-04: MDIO budget wrapper around the BSP hook table. Every MDIO call in a
 * step is counted; once SVC_ETH_STEP_MDIO_BUDGET calls were made, further calls
 * fail without touching the bus, so a step never exceeds the budget. */
static eth_bsp_if_t s_budget_bsp ETH_NET_DATA_SECTION;
static const eth_bsp_if_t *s_real_bsp ETH_NET_DATA_SECTION;

static svc_eth_ctx_t s_ctx ETH_NET_DATA_SECTION;
static eth_snapshot_t s_snap[2] ETH_NET_DATA_SECTION;
/* Slot count derived from the array, so the init bound cannot drift from it. */
#define SVC_ETH_SNAPSHOT_SLOT_COUNT ((uint32_t)(sizeof(s_snap) / sizeof(s_snap[0])))
_Static_assert((sizeof(s_snap) / sizeof(s_snap[0])) == 2u,
               "snapshot double buffer has 2 slots");
static volatile uint32_t s_snap_active ETH_NET_DATA_SECTION;
/* Set by the EXTI1 ISR (svc_eth_int_isr), taken by eth_net with exchange. */
static volatile uint32_t s_int_flag ETH_NET_DATA_SECTION;

/* WP5-01: request/response path. Single outstanding request, serialised by
 * s_client_mutex. eth_net posts {req_id, status, value} to a 1-deep response
 * queue. The client drains stale responses (mismatched req_id) before posting
 * and ignores a mismatched response while waiting. No shared slot state, so no
 * timeout race can wedge the path. */
static uint32_t s_next_id ETH_NET_DATA_SECTION;

static osal_queue_storage_t s_rsp_q_storage ETH_NET_DATA_SECTION;
static uint8_t s_rsp_q_buf[SVC_ETH_RESPONSE_QUEUE_DEPTH * sizeof(svc_eth_response_t)] ETH_NET_DATA_SECTION;
static osal_queue_handle_t s_rsp_q ETH_NET_DATA_SECTION;

static osal_queue_storage_t s_req_q_storage ETH_NET_DATA_SECTION;
static uint8_t s_req_q_buf[SVC_ETH_REQUEST_QUEUE_DEPTH * sizeof(svc_eth_request_t)] ETH_NET_DATA_SECTION;
static osal_queue_handle_t s_req_q ETH_NET_DATA_SECTION;
static osal_mutex_storage_t s_client_mutex_storage ETH_NET_DATA_SECTION;
static osal_mutex_handle_t s_client_mutex ETH_NET_DATA_SECTION;

/* Data memory barrier (WP5-02). On Cortex-M7 this is DMB; on the host a
 * sequentially consistent atomic fence. */
static void eth_dmb(void)
{
#if defined(__arm__)
    __asm volatile ("dmb" ::: "memory");
#else
    __sync_synchronize();
#endif
}

static void snapshot_publish(void)
{
    uint32_t active = s_snap_active;
    uint32_t next = (active == 0u) ? 1u : 0u;
    eth_snapshot_t *dst = &s_snap[next];
    const eth_snapshot_t *cur = &s_snap[active];
    *dst = *cur;
    dst->sequence = cur->sequence + 1u;
    dst->link_up_count = s_ctx.link_up_count;
    dst->link_down_count = s_ctx.link_down_count;
    dst->link_state = s_ctx.last_link;
    dst->role = s_ctx.phy.role;
    dst->phy_id1 = s_ctx.phy.phy_id1;
    dst->phy_id2 = s_ctx.phy.phy_id2;
    dst->phy_id_ok = s_ctx.phy.phy_id_ok;
    dst->bus_error_count = eth_mac_bus_error_count(&s_ctx.mac);
    dst->int_pending = (s_int_flag != 0u);
    /* Seqlock writer: all slot writes complete before the index switch. */
    eth_dmb();
    s_snap_active = next;
    eth_dmb();
}

/* KC-18: worst-case MDIO time of one step, in microseconds (WP5-04). */
#define SVC_ETH_STEP_MDIO_WORST_US (SVC_ETH_STEP_MDIO_BUDGET * ETH_BSP_MDIO_OP_TIMEOUT_US)
_Static_assert((ETH_BSP_MDIO_C22_FRAME_US * 2u) == ETH_BSP_MDIO_C45_ACCESS_US,
               "clause 45 MMD access is two clause 22 frames");
_Static_assert(ETH_BSP_MDIO_C45_ACCESS_US <= ETH_BSP_MDIO_OP_TIMEOUT_US,
               "per-call cap must cover a clause 45 access");
_Static_assert((ETH_BSP_MDIO_FRAME_BITS / 1u) == ETH_BSP_MDIO_C22_FRAME_US,
               "64 MDC bits at 1 MHz is 64 us");
_Static_assert(ETH_BSP_MDC_MIN_KHZ == 1000u, "worst-case MDC assumption");
_Static_assert(SVC_ETH_STEP_MDIO_WORST_US <= 200000u, "step MDIO time within 200 ms");

static bool budget_take(void)
{
    bool ok = false;
    if (s_ctx.mdio_ops_left > 0u) {
        s_ctx.mdio_ops_left--;
        ok = true;
    } else {
        s_ctx.mdio_budget_hits++;
    }
    return ok;
}

static bool budget_mdio_read(uint8_t phy_addr, uint8_t reg, uint16_t *out_val)
{
    bool ok = false;
    if (budget_take()) {
        ok = s_real_bsp->mdio_read(phy_addr, reg, out_val);
    }
    return ok;
}

static bool budget_mdio_write(uint8_t phy_addr, uint8_t reg, uint16_t val)
{
    bool ok = false;
    if (budget_take()) {
        ok = s_real_bsp->mdio_write(phy_addr, reg, val);
    }
    return ok;
}

eth_if_status_t svc_eth_init(const eth_bsp_if_t *bsp, uint8_t phy_addr)
{
    eth_if_status_t st;
    if (bsp != NULL) {
        s_real_bsp = bsp;
        s_budget_bsp = *bsp;
        s_budget_bsp.mdio_read = budget_mdio_read;
        s_budget_bsp.mdio_write = budget_mdio_write;
    }
    st = dp83tc812_init(&s_ctx.phy, (bsp != NULL) ? &s_budget_bsp : NULL, phy_addr);
    if (st == ETH_IF_OK) {
        st = eth_mac_init(&s_ctx.mac, bsp);
    }
    if ((st == ETH_IF_OK) && (bsp->int_flag_take == NULL)) {
        st = ETH_IF_ERR_PARAM;
    }
    if (st == ETH_IF_OK) {
        if (osal_queue_create_static(&s_req_q_storage, s_req_q_buf, SVC_ETH_REQUEST_QUEUE_DEPTH,
                                     (uint32_t)sizeof(svc_eth_request_t), &s_req_q) != OSAL_OK) {
            st = ETH_IF_ERR_BUS_ERROR;
        }
    }
    if (st == ETH_IF_OK) {
        if (osal_mutex_create_static(&s_client_mutex_storage, &s_client_mutex) != OSAL_OK) {
            st = ETH_IF_ERR_BUS_ERROR;
        }
    }
    if (st == ETH_IF_OK) {
        if (osal_queue_create_static(&s_rsp_q_storage, s_rsp_q_buf, SVC_ETH_RESPONSE_QUEUE_DEPTH,
                                     (uint32_t)sizeof(svc_eth_response_t), &s_rsp_q) != OSAL_OK) {
            st = ETH_IF_ERR_BUS_ERROR;
        }
    }
    if (st == ETH_IF_OK) {
        uint32_t i;
        for (i = 0u; i < SVC_ETH_SNAPSHOT_SLOT_COUNT; i++) {
            s_snap[i].sequence = 0u;
            s_snap[i].link_up_count = 0u;
            s_snap[i].link_down_count = 0u;
            s_snap[i].bus_error_count = 0u;
            s_snap[i].link_state = ETH_LINK_DOWN;
            s_snap[i].role = ETH_ROLE_FOLLOWER;
            s_snap[i].phy_id1 = 0u;
            s_snap[i].phy_id2 = 0u;
            s_snap[i].phy_id_ok = false;
            s_snap[i].int_pending = false;
        }
        s_snap_active = 0u;
        s_int_flag = 0u;
        s_next_id = 0u;
        s_ctx.link_up_count = 0u;
        s_ctx.link_down_count = 0u;
        s_ctx.mdio_ops_left = SVC_ETH_STEP_MDIO_BUDGET;
        s_ctx.mdio_budget_hits = 0u;
        s_ctx.bsp = &s_budget_bsp;
        s_ctx.checkin_seq = 0u;
        s_ctx.last_wake_ms = 0u;
        s_ctx.last_link = ETH_LINK_DOWN;
        s_ctx.bringup_done = false;
        s_ctx.irq_enabled = false;
        s_ctx.initialised = true;
        st = dp83tc812_reset_start(&s_ctx.phy);
    } else {
        s_ctx.initialised = false;
    }
    return st;
}

bool svc_eth_is_initialised(void)
{
    return s_ctx.initialised;
}

void svc_eth_int_isr(void)
{
    /* Flag only (architecture v1.5 Section 4). Single writer (EXTI1 ISR). */
    s_int_flag = 1u;
}

/* Bring-up after reset release: PHY ID, default Follower role, link IRQ enable,
 * then MAC/DMA configuration. Runs once per successful reset. */
static void bringup_after_reset(void)
{
    eth_if_status_t st = dp83tc812_check_id(&s_ctx.phy);
    if (st == ETH_IF_OK) {
        st = dp83tc812_set_role(&s_ctx.phy, ETH_ROLE_FOLLOWER);
    }
    if (st == ETH_IF_OK) {
        st = dp83tc812_enable_link_irq(&s_ctx.phy);
        s_ctx.irq_enabled = (st == ETH_IF_OK);
    }
    if (st == ETH_IF_OK) {
        (void)eth_mac_configure(&s_ctx.mac);
    }
    /* ID mismatch or MDIO failure: recorded in the snapshot; retried next reset only. */
    s_ctx.bringup_done = true;
}

static void poll_link(void)
{
    eth_link_state_t link = ETH_LINK_ERROR;
    if (dp83tc812_read_link(&s_ctx.phy, &link) == ETH_IF_OK) {
        if ((s_ctx.last_link != ETH_LINK_UP) && (link == ETH_LINK_UP)) {
            s_ctx.link_up_count++;
        } else if ((s_ctx.last_link == ETH_LINK_UP) && (link != ETH_LINK_UP)) {
            s_ctx.link_down_count++;
        } else {
            /* no transition */
        }
        s_ctx.last_link = link;
    } else {
        s_ctx.last_link = ETH_LINK_ERROR;
    }
}

static void handle_interrupt(void)
{
    /* WP5-02: take-and-clear the flag BEFORE the MISR1 read, so an interrupt
     * arriving during the MDIO read sets it again and is handled next step. */
    bool flagged = (__sync_lock_test_and_set(&s_int_flag, 0u) != 0u);
    if (s_ctx.bsp->int_flag_take()) {
        flagged = true;
    }
    if (flagged) {
        uint16_t misr1 = 0u;
        /* MISR1 status bits clear on read (SNLS654D Section 8.2.7). */
        (void)dp83tc812_read_reg(&s_ctx.phy, DP83TC812_REG_MISR1, &misr1);
        poll_link();
    }
}

static void execute_request(const svc_eth_request_t *req)
{
    eth_if_status_t st;
    uint16_t val = 0u;
    svc_eth_response_t rsp;
    if (dp83tc812_reset_state(&s_ctx.phy) != DP83TC812_RST_READY) {
        st = ETH_IF_ERR_NOT_INIT;
    } else if (req->kind == SVC_ETH_REQ_SET_ROLE) {
        st = dp83tc812_set_role(&s_ctx.phy, req->role);
    } else if (req->kind == SVC_ETH_REQ_READ_REG) {
        st = dp83tc812_read_reg(&s_ctx.phy, req->reg, &val);
    } else if (req->kind == SVC_ETH_REQ_READ_MMD) {
        st = dp83tc812_read_mmd(&s_ctx.phy, req->devad, req->mmd_reg, &val);
    } else {
        st = ETH_IF_ERR_PARAM;
    }

    rsp.req_id = req->id;
    rsp.status = st;
    rsp.value = val;
    /* 1-deep queue: if a stale response still sits there, drop it first so the
     * newest response is the one kept. Failure to post is not fatal: the client
     * times out on its bounded wait and the next client drains the queue. */
    if (osal_queue_send(s_rsp_q, &rsp, OSAL_WAIT_NONE) == OSAL_ERR_FULL) {
        svc_eth_response_t stale;
        (void)osal_queue_recv(s_rsp_q, &stale, OSAL_WAIT_NONE);
        (void)osal_queue_send(s_rsp_q, &rsp, OSAL_WAIT_NONE);
    }
}

static void process_requests(void)
{
    svc_eth_request_t req;
    uint32_t n;
    /* Bounded: at most the queue depth per step. */
    for (n = 0u; n < SVC_ETH_REQUEST_QUEUE_DEPTH; n++) {
        if (osal_queue_recv(s_req_q, &req, OSAL_WAIT_NONE) != OSAL_OK) {
            break;
        }
        execute_request(&req);
    }
    snapshot_publish();
}

eth_if_status_t svc_eth_step(void)
{
    eth_if_status_t st;
    if (!s_ctx.initialised) {
        st = ETH_IF_ERR_NOT_INIT;
    } else {
        /* WP5-04: reset the per-step MDIO budget. */
        s_ctx.mdio_ops_left = SVC_ETH_STEP_MDIO_BUDGET;
        /* reset_poll returns PARAM only for a NULL phy/port; s_ctx.phy is valid after init. */
        (void)dp83tc812_reset_poll(&s_ctx.phy);
        st = ETH_IF_OK;
        if (dp83tc812_reset_state(&s_ctx.phy) == DP83TC812_RST_READY) {
            bool recovered = false;
            if (!s_ctx.bringup_done) {
                bringup_after_reset();
            }
            if (s_ctx.phy.phy_id_ok) {
                handle_interrupt();
                poll_link();
                if (eth_mac_poll_bus_error(&s_ctx.mac, &recovered) != ETH_IF_OK) {
                    st = ETH_IF_ERR_BUS_ERROR;
                }
            }
        }
        process_requests();
        snapshot_publish();
        s_ctx.checkin_seq++;
        /* QM liveness only (contracts v1.2 supervision_checkin_qm, KC-06); never affects the IWDG. */
        (void)supervision_checkin_qm(SUPERVISION_QM_TASK_ETH_NET, s_ctx.checkin_seq, osal_tick_ms());
    }
    return st;
}

#if defined(ETH_NET_HOST_TEST)
/* Host-test hook: lets a test simulate a writer racing the snapshot copy. */
void (*svc_eth_test_copy_hook)(void) = NULL;
/* Host-test hook: runs just before the client receives a response. */
void (*svc_eth_test_before_recv)(void) = NULL;
/* Host-test hook: runs after each receive of drain_responses(); the argument is
 * the 1-based receive number. Lets a test post a response between receives. */
void (*svc_eth_test_after_drain_recv)(uint32_t recv_no) = NULL;
/* Host-test hook: runs eth_net work while a client waits (single-threaded host). */
bool svc_eth_test_pump_on_wait = true;
osal_mutex_handle_t s_client_mutex_peek(void);
osal_mutex_handle_t s_client_mutex_peek(void)
{
    return s_client_mutex;
}

void svc_eth_test_after_copy(void);
void svc_eth_test_after_copy(void)
{
    if (svc_eth_test_copy_hook != NULL) {
        svc_eth_test_copy_hook();
    }
}

void svc_eth_test_publish(void);
void svc_eth_test_publish(void)
{
    snapshot_publish();
}

void svc_eth_test_bump_seq(void);
void svc_eth_test_bump_seq(void)
{
    /* Same active buffer, newer sequence: exercises the sequence half of the check. */
    s_snap[0].sequence++;
    s_snap[1].sequence++;
}

/* Host-test hook: queue a raw request without a client, to fill the queue or
 * inject an unknown kind. */
bool svc_eth_test_push_raw(uint32_t kind, uint32_t id);
bool svc_eth_test_push_raw(uint32_t kind, uint32_t id)
{
    svc_eth_request_t req = { SVC_ETH_REQ_SET_ROLE, id, ETH_ROLE_FOLLOWER, 0u, 0u, 0u };
    req.kind = (svc_eth_req_kind_t)kind;
    return osal_queue_send(s_req_q, &req, OSAL_WAIT_NONE) == OSAL_OK;
}

/* Host-test hook: post a response with an arbitrary id into the response queue. */
bool svc_eth_test_post_response(uint32_t id);
bool svc_eth_test_post_response(uint32_t id)
{
    svc_eth_response_t rsp;
    rsp.req_id = id;
    rsp.status = ETH_IF_ERR_BUS_ERROR;
    rsp.value = 0xDEADu;
    return osal_queue_send(s_rsp_q, &rsp, OSAL_WAIT_NONE) == OSAL_OK;
}

/* Host-test hook: freeze the OSAL tick so the bounded poll loop runs out. */
void svc_eth_test_exhaust_budget(void);
void svc_eth_test_exhaust_budget(void)
{
    s_ctx.mdio_ops_left = 0u;
}

void svc_eth_test_set_next_id(uint32_t id);
void svc_eth_test_set_next_id(uint32_t id)
{
    s_next_id = id;
}

#endif

void svc_eth_task(void *arg)
{
    (void)arg;
    for (;;) {
        (void)svc_eth_step();
        /* Period is a non-zero constant and last_wake_ms is non-NULL, so the only
         * documented failure (OSAL_ERR_PARAM) cannot occur. */
        (void)osal_delay_until_ms(&s_ctx.last_wake_ms, SVC_ETH_POLL_PERIOD_MS);
#if defined(ETH_NET_HOST_TEST)
        break; /* host test: one iteration */
#endif
    }
}

eth_if_status_t eth_if_get_snapshot(eth_snapshot_t *out_snap)
{
    eth_if_status_t st;
    if (out_snap == NULL) {
        st = ETH_IF_ERR_PARAM;
    } else if (!s_ctx.initialised) {
        st = ETH_IF_ERR_NOT_INIT;
    } else {
        uint32_t idx;
        uint32_t seq_before;
        uint32_t tries;
        /* Bounded seqlock-style retry (KC-04: every wait bounded). No critical
         * section is used (KC-01: BASEPRI writes are ignored when unprivileged). */
        st = ETH_IF_ERR_BUS_ERROR;
        for (tries = 0u; tries < SVC_ETH_SNAPSHOT_MAX_TRIES; tries++) {
            /* Seqlock reader: index read, barrier, copy, barrier, re-check. */
            idx = s_snap_active;
            eth_dmb();
            seq_before = s_snap[idx].sequence;
            *out_snap = s_snap[idx];
#if defined(ETH_NET_HOST_TEST)
            svc_eth_test_after_copy();
#endif
            eth_dmb();
            if ((idx == s_snap_active) &&
                (s_snap[idx].sequence == seq_before)) {
                st = ETH_IF_OK;
                break;
            }
        }
    }
    return st;
}

/* Client side of the request path. Called from the service task. WP5-01. */
static void drain_responses(void)
{
    svc_eth_response_t stale;
    uint32_t n;
    /* Bounded by the queue depth. */
    for (n = 0u; n < SVC_ETH_RESPONSE_QUEUE_DEPTH; n++) {
        if (osal_queue_recv(s_rsp_q, &stale, OSAL_WAIT_NONE) != OSAL_OK) {
#if defined(ETH_NET_HOST_TEST)
            if (svc_eth_test_after_drain_recv != NULL) {
                svc_eth_test_after_drain_recv(n + 1u);
            }
#endif
            break;
        }
#if defined(ETH_NET_HOST_TEST)
        if (svc_eth_test_after_drain_recv != NULL) {
            svc_eth_test_after_drain_recv(n + 1u);
        }
#endif
    }
}

static eth_if_status_t client_request(svc_eth_request_t *req, uint16_t *out_val)
{
    eth_if_status_t st;
    if (!s_ctx.initialised) {
        st = ETH_IF_ERR_NOT_INIT;
    } else if (osal_mutex_lock(s_client_mutex, SVC_ETH_CLIENT_LOCK_MS) != OSAL_OK) {
        st = ETH_IF_ERR_BUS_ERROR;
    } else {
        uint32_t start;
        bool done = false;
        /* Discard any late response from an earlier timed-out request. */
        drain_responses();
        s_next_id++;
        if (s_next_id == 0u) {
            s_next_id = 1u; /* monotonic, skip 0 after wrap */
        }
        req->id = s_next_id;
        if (osal_queue_send(s_req_q, req, OSAL_WAIT_NONE) != OSAL_OK) {
            st = ETH_IF_ERR_BUS_ERROR;
        } else {
            st = ETH_IF_ERR_MDIO_TIMEOUT;
            start = osal_tick_ms();
            /* Bounded wait: at most SVC_ETH_REQUEST_TIMEOUT_MS, and at most
             * SVC_ETH_RESPONSE_MAX_POLLS receives (host stub does not block). */
            for (uint32_t polls = 0u; (polls < SVC_ETH_RESPONSE_MAX_POLLS) && !done; polls++) {
                svc_eth_response_t rsp;
#if defined(ETH_NET_HOST_TEST)
                if (svc_eth_test_pump_on_wait) {
                    process_requests();
                }
                if (svc_eth_test_before_recv != NULL) {
                    svc_eth_test_before_recv();
                }
#endif
                if (osal_queue_recv(s_rsp_q, &rsp, OSAL_WAIT_NONE) == OSAL_OK) {
                    if (rsp.req_id == req->id) {
                        st = rsp.status;
                        if (out_val != NULL) {
                            *out_val = rsp.value;
                        }
                        done = true;
                    }
                    /* Mismatched id: stale late response, discarded. */
                } else if ((uint32_t)(osal_tick_ms() - start) >= SVC_ETH_REQUEST_TIMEOUT_MS) {
                    done = true; /* timed out: st stays MDIO_TIMEOUT */
                } else {
                    /* Yield one tick; period must be non-zero (osal contract). */
                    uint32_t nap = osal_tick_ms();
                    (void)osal_delay_until_ms(&nap, 1u);
                }
            }
        }
        (void)osal_mutex_unlock(s_client_mutex);
    }
    return st;
}

eth_if_status_t eth_if_set_role(eth_role_t role)
{
    eth_if_status_t st;
    if ((role != ETH_ROLE_FOLLOWER) && (role != ETH_ROLE_LEADER)) {
        st = ETH_IF_ERR_PARAM;
    } else {
        svc_eth_request_t req = { SVC_ETH_REQ_SET_ROLE, 0u, role, 0u, 0u, 0u };
        st = client_request(&req, NULL);
    }
    return st;
}

eth_if_status_t eth_if_phy_read_reg(uint8_t reg_addr, uint16_t *out_val)
{
    eth_if_status_t st;
    if ((out_val == NULL) || (reg_addr > DP83TC812_CLAUSE22_REG_MAX)) {
        st = ETH_IF_ERR_PARAM;
    } else {
        svc_eth_request_t req = { SVC_ETH_REQ_READ_REG, 0u, ETH_ROLE_FOLLOWER, 0u, reg_addr, 0u };
        st = client_request(&req, out_val);
    }
    return st;
}

eth_if_status_t eth_if_phy_read_mmd(uint8_t devad, uint16_t reg_addr, uint16_t *out_val)
{
    eth_if_status_t st;
    if ((out_val == NULL) || (devad > DP83TC812_DEVAD_MAX)) {
        st = ETH_IF_ERR_PARAM;
    } else {
        svc_eth_request_t req = { SVC_ETH_REQ_READ_MMD, 0u, ETH_ROLE_FOLLOWER, devad, 0u, reg_addr };
        st = client_request(&req, out_val);
    }
    return st;
}

eth_if_status_t eth_if_publish_telemetry(const uint8_t *payload, uint32_t payload_len)
{
    eth_if_status_t st;
    /* eth_if.h: payload non-null, length 1..ETH_IF_MAX_PAYLOAD, else PARAM.
     * CD-06: valid requests still return UNSUPPORTED in v1.
     * No Ethernet transmit, control, torque/velocity or LV path (D5, D7). */
    if ((payload == NULL) || (payload_len == 0u) || (payload_len > ETH_IF_MAX_PAYLOAD)) {
        st = ETH_IF_ERR_PARAM;
    } else {
        st = ETH_IF_ERR_UNSUPPORTED;
    }
    return st;
}
