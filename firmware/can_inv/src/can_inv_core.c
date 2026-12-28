/*
 * KDI-1 WP4 CAN: can_inv core (Phase A skeleton) implementing contract can_inv_if.h.
 *
 * Citations: see can_inv_core.h, can_inv_bus_silent.h, can_inv_codec.h.
 * Concurrency (KC-01): no osal_critical_enter/exit. Only the can_inv task writes s_core
 * and calls drv_fdcan_hw_init() during pre-scheduler init. Other tasks hand requests over through
 * request flags exchanged atomically (disable, clear) or sequence-numbered request slots (EEPROM get, bus
 * config). The snapshot is a double buffer guarded by a seqlock with a DMB on the
 * writer and on the reader; every service-facing API reads the snapshot only.
 * LV state is polled from safety_ctrl_get_state() every cycle and PD2/CAN_STB is
 * driven from it through bsp_pd2 (contracts v1.2).
 * OSAL_WAIT_FOREVER is never used; EEPROM get timeout is bounded to 100 ms.
 */
#include "can_inv_core.h"

#include <stddef.h>
#include <string.h>

#include "bsp_pd2.h"
#include "can_inv_bit_timing.h"
#include "can_inv_bus_silent.h"
#include "can_inv_codec.h"
#include "drv_fdcan.h"
#include "osal.h"
#include "safety_ctrl.h"
#include "supervision_if.h"

typedef struct {
    bool     initialised;
    bool     configured;
    bool     lv_effective;
    bool     bus_off;
    bool     telem_seen;
    uint32_t last_rx_ms;
    uint32_t rx_count;
    uint32_t bitrate_bps;
    uint32_t sequence;
    uint32_t upstream_ms;
    can_inv_state_msg_t last_state;
    bool     disable_pending;
    bool     clear_pending;
    bool     upstream_seen;
    bool     upstream_stale;
    bool     stale_disable_sent;
    uint32_t stale_disable_ms;
    uint32_t bus_off_count;
    uint32_t rx_dropped;
    uint32_t eep_handled_seq;
    bool     eep_waiting;
} can_inv_core_t;

static can_inv_core_t s_core;

/* Supervision handle bound once by privileged pre-scheduler init (KC-06 / CD-13). */
static supervision_handle_t s_sup_handle = { 0u };
static bool     s_sup_bound = false;
static uint32_t s_sup_checkin_failures = 0u;

/* Written by other tasks, consumed by can_inv with an atomic exchange. */
static volatile bool s_disable_req_in = false;
static volatile bool s_clear_req_in = false;

/* Bus config handover: service writes s_cfg_bitrate, then releases s_cfg_req_seq.
 * can_inv acquires s_cfg_req_seq and sets s_cfg_done_seq when the request is retired. */
static volatile uint32_t s_cfg_bitrate = 0u;
static volatile uint32_t s_cfg_req_seq = 0u;
static volatile uint32_t s_cfg_done_seq = 0u;

/* ISR to task RX queue: static OSAL queue (architecture v1.5 section 3). */
#define CAN_INV_RX_QUEUE_DEPTH (16u)
typedef struct {
    can_inv_frame_t frame;
    uint32_t        rx_ms;
} can_inv_rx_item_t;
static osal_queue_handle_t s_rx_q = { NULL };
static volatile uint32_t s_rx_q_drops = 0u;

/* EEPROM get exchange between the service task and can_inv (single aligned words).
 * Service writes s_eep_field then increments s_eep_req_seq. can_inv publishes
 * s_eep_done_seq = request sequence and s_eep_done_rsp when a 0x01D arrived. */
static volatile uint32_t s_eep_req_seq = 0u;
static volatile uint32_t s_eep_field = 0u;
static volatile uint32_t s_eep_done_seq = 0u;
static volatile uint32_t s_eep_done_rsp = 0u;
static volatile uint32_t s_eep_cancel_seq = 0u;

/* Latched FDCAN INIT handshake timeout (Lead bring-up condition). Outside s_core so
 * a repeated can_inv_init() cannot clear it; cleared only by reset. */
static bool s_hw_fault = false;

/* Snapshot double buffer guarded by a seqlock: writer can_inv, readers retry while
 * the generation is odd or changed across the copy. s_pub_bus_off is published with
 * the snapshot for service-side bus-off checks. */
static can_inv_snapshot_t s_snap[2];
static volatile uint32_t  s_snap_active = 0u;
static volatile uint32_t  s_snap_gen = 0u;
static volatile bool      s_pub_bus_off[2] = { false, false };
#if defined(CAN_INV_HOST_TEST) && defined(BUILD_PROFILE_RELEASE)
#error "CAN_INV_HOST_TEST hooks must not be compiled in a RELEASE build"
#endif
#if defined(CAN_INV_HOST_TEST)
static uint32_t s_test_seqlock_disturb = 0u;
/* Bounded-loop tests: disturb this many reader attempts, then let the read succeed;
 * s_test_seqlock_tries counts the attempts of the last core_read_published() call. */
static uint32_t s_test_seqlock_tear_left = 0u;
static uint32_t s_test_seqlock_tries = 0u;
static bool s_test_seqlock_odd = false;
/* Set by can_inv_test_reset_hw_fault(); consumed by core_latch_hw_fault(). */
static bool s_test_hw_fault_reset_pending = false;
void can_inv_test_seqlock_disturb(uint32_t mode);
void can_inv_test_seqlock_disturb(uint32_t mode)
{
    s_test_seqlock_disturb = mode;
}

void can_inv_test_seqlock_tear_left(uint32_t n)
{
    s_test_seqlock_tear_left = n;
}

uint32_t can_inv_test_seqlock_tries(void)
{
    return s_test_seqlock_tries;
}

void can_inv_test_seqlock_tries_clear(void)
{
    s_test_seqlock_tries = 0u;
}
void can_inv_test_set_cfg_bitrate(uint32_t bitrate);
void can_inv_test_set_cfg_bitrate(uint32_t bitrate)
{
    s_cfg_bitrate = bitrate;
}
#endif

#if defined(__arm__)
#define CAN_INV_DMB() __asm volatile ("dmb" ::: "memory")
#else
/* Host builds: full compiler and CPU fence stands in for the Cortex-M7 DMB. */
#define CAN_INV_DMB() __atomic_thread_fence(__ATOMIC_SEQ_CST)
#endif

/* Exchange a request flag with false. GCC __atomic_exchange_n compiles to LDREX/STREX
 * on Cortex-M7, so a concurrent set from another task is not lost. Used instead of
 * C11 _Atomic because cppcheck's MISRA addon cannot parse <stdatomic.h> (DEV-407). */
static bool can_inv_exchange_flag(volatile bool *flag)
{
    return __atomic_exchange_n(flag, false, __ATOMIC_ACQ_REL);
}

static void core_handle_rx(const can_inv_frame_t *frame, uint32_t now_ms);
static void core_bus_off_update(void);
static void core_stale_upstream(uint32_t now_ms);
static void core_eeprom_step(void);
static void core_bus_config_step(void);

/* Supervision check-in with the handle bound once before the scheduler starts. */
static void core_supervision_checkin(uint32_t seq, uint32_t now_ms)
{
    if (s_sup_bound) {
        if (supervision_checkin_safety(s_sup_handle, seq, now_ms) != SUPERVISION_OK) {
            s_sup_checkin_failures++;
        }
    } else {
        /* No handle bound: integration did not register can_inv before scheduler start.
         * Nothing is checked in, so the monitor sees a missed deadline (fail-safe). */
        s_sup_checkin_failures++;
    }
}

/* Latch the HW fault once: request Disable through safety_ctrl exactly once. From then
 * on check-ins stop permanently and every contract API refuses (DEV-410). */
static void core_latch_hw_fault(void)
{
    /* Once-only Disable request. Cleared only by reset, like s_hw_fault.
     * Block scope on every build (MISRA C:2012 Rule 8.9). */
    static bool s_hw_fault_disable_sent = false;
#if defined(CAN_INV_HOST_TEST)
    /* Host-test reset is applied here, on the next latch, so the reset hook does
     * not need access to this static. Absent from target and RELEASE builds. */
    if (s_test_hw_fault_reset_pending) {
        s_hw_fault_disable_sent = false;
        s_test_hw_fault_reset_pending = false;
    }
#endif
    s_hw_fault = true;
    if (!s_hw_fault_disable_sent) {
        s_hw_fault_disable_sent = true;
        (void)safety_ctrl_request(SAFETY_REQ_DISABLE, SAFETY_SRC_INTERNAL);
    }
}

static bool core_state_allows_lv_active(safety_state_t st)
{
    return (st == SAFETY_STATE_LV_ENABLING) || (st == SAFETY_STATE_LV_ON) ||
           (st == SAFETY_STATE_SHUTDOWN);
}

/* LV feed off states (architecture v1.5 section 12): SAFE_OFF, STANDBY_LV_OFF, FAULT_OFF.
 * Any other or invalid state counts as not off (safer side). */
static bool core_state_lv_off(safety_state_t st)
{
    return (st == SAFETY_STATE_SAFE_OFF) || (st == SAFETY_STATE_STANDBY_LV_OFF) ||
           (st == SAFETY_STATE_FAULT_OFF);
}

static bool core_telemetry_fresh(uint32_t now_ms)
{
    bool fresh = false;

    if (s_core.telem_seen) {
        fresh = ((uint32_t)(now_ms - s_core.last_rx_ms) <= CAN_INV_TELEMETRY_FRESH_MS);
    }
    return fresh;
}

static void core_publish(uint32_t now_ms)
{
    const uint32_t next = (s_snap_active == 0u) ? 1u : 0u;
    can_inv_snapshot_t *s = &s_snap[next];

    /* Seqlock writer: odd generation while the inactive slot is being written. */
    s_snap_gen = s_snap_gen + 1u;
    CAN_INV_DMB();

    (void)memset(s, 0, sizeof(*s));
    s->sequence = s_core.sequence;
    s->last_rx_ms = s_core.last_rx_ms;
    s->rx_age_ms = s_core.telem_seen ? (uint32_t)(now_ms - s_core.last_rx_ms) : 0u;
    s->rx_frame_count = s_core.rx_count;
    s->tx_frame_count = drv_fdcan_tx_count();
    s->bus_off_count = s_core.bus_off_count;
    s->tx_err_count = drv_fdcan_tec();
    s->rx_err_count = drv_fdcan_rec();
    s->bitrate_bps = s_core.bitrate_bps;
    s->inv_state = s_core.telem_seen ? s_core.last_state.state : CAN_INV_STATE_UNKNOWN;
    s->fault_bits = s_core.last_state.fault_bits;
    s->millis_since_last_cmd = s_core.last_state.millis_since_last_cmd;
    s->telemetry_present = core_telemetry_fresh(now_ms);
    s->configured = s_core.configured;
    s->bus_monitoring_mode = drv_fdcan_monitoring_mode();
    s->fd_enabled = false;
    s->transceiver_active = !bsp_pd2_is_standby();
    s_pub_bus_off[next] = s_core.bus_off;
    CAN_INV_DMB();
    s_snap_active = next;
    CAN_INV_DMB();
    s_snap_gen = s_snap_gen + 1u;
}

/* Seqlock reader retry bound (WP4-09, KC-04: no unbounded loops). A writer holds the
 * generation odd only for one short publish, so exhaustion means the snapshot could
 * not be read consistently. */
#define CAN_INV_SEQLOCK_READ_RETRIES (8u)

/* Seqlock reader. Copies the published snapshot and the published bus-off flag.
 * Returns false after CAN_INV_SEQLOCK_READ_RETRIES failed attempts; the outputs are
 * then zeroed with telemetry_present = false (telemetry treated as not fresh). */
static bool core_read_published(can_inv_snapshot_t *out, bool *bus_off)
{
    uint32_t before;
    uint32_t after;
    uint32_t tries = 0u;
    bool consistent;

    do {
        uint32_t idx;

#if defined(CAN_INV_HOST_TEST)
        if (s_test_seqlock_disturb == 2u) {
            s_snap_gen = s_snap_gen + 1u; /* reader starts while a writer is in progress */
            s_test_seqlock_odd = true;
            s_test_seqlock_disturb = 0u;
        }
#endif
#if defined(CAN_INV_HOST_TEST)
        s_test_seqlock_tries++;
#endif
        before = s_snap_gen;
        CAN_INV_DMB();
        idx = (s_snap_active == 0u) ? 0u : 1u;
#if defined(CAN_INV_HOST_TEST)
        /* Host only: simulate a writer pre-empting the reader (seqlock retry path). */
        if (s_test_seqlock_tear_left > 0u) {
            s_snap_gen = s_snap_gen + 2u; /* changed across the copy, counted */
            s_test_seqlock_tear_left--;
        } else if (s_test_seqlock_disturb == 3u) {
            s_snap_gen = s_snap_gen + 2u; /* writer keeps pre-empting: retries exhaust */
        } else if (s_test_seqlock_disturb != 0u) {
            s_snap_gen = s_snap_gen + 2u; /* changed across the copy */
            s_test_seqlock_disturb = 0u;
        } else {
            /* No disturbance. */
        }
#endif
        *out = s_snap[idx];
        *bus_off = s_pub_bus_off[idx];
        CAN_INV_DMB();
        after = s_snap_gen;
#if defined(CAN_INV_HOST_TEST)
        if (s_test_seqlock_odd) {
            s_snap_gen = s_snap_gen - 1u; /* writer finished after the reader sampled */
            s_test_seqlock_odd = false;
        }
#endif
        tries++;
        consistent = (before == after) && ((before & 1u) == 0u);
    } while ((!consistent) && (tries < CAN_INV_SEQLOCK_READ_RETRIES));

    if (!consistent) {
        (void)memset(out, 0, sizeof(*out));
        out->inv_state = CAN_INV_STATE_UNKNOWN;
        out->telemetry_present = false;
        *bus_off = false;
    }
    return consistent;
}

can_inv_status_t can_inv_init(const bsp_flash_cfg_block_t *cfg, bool cfg_crc_valid)
{
    can_inv_status_t st = CAN_INV_ERR_NOT_CONFIGURED;
    can_inv_bit_timing_t timing;
    bool configured = false;

    (void)memset(&s_core, 0, sizeof(s_core));
    (void)memset(s_snap, 0, sizeof(s_snap));
    s_snap_active = 0u;
    s_disable_req_in = false;
    s_clear_req_in = false;
    s_cfg_req_seq = 0u;
    s_cfg_done_seq = 0u;
    s_snap_gen = 0u;
    s_core.last_state.state = CAN_INV_STATE_UNKNOWN;

    if ((cfg != NULL) && cfg_crc_valid &&
        (cfg->magic == BSP_FLASH_CFG_MAGIC) && (cfg->version == BSP_FLASH_CFG_VERSION) &&
        (cfg->can_fd_enable == 0u) &&
        can_inv_bit_timing_lookup(cfg->can_bitrate_bps, &timing)) {
        configured = true;
    }
    if (!configured) {
        /* Fall back to the default timing for listen-only monitoring (section 14). */
        (void)can_inv_bit_timing_lookup(CAN_INV_DEFAULT_BITRATE_BPS, &timing);
    }
    s_core.configured = configured;
    s_core.bitrate_bps = timing.bitrate_bps;
    if (s_hw_fault || drv_fdcan_hw_faulted() ||
        (drv_fdcan_hw_init(&timing, !configured) != DRV_FDCAN_OK)) {
        /* Latched before this call (reset is the only clear), or INIT timeout now. */
        core_latch_hw_fault();
    }
    drv_fdcan_set_tx_allowed(false);
    if (s_rx_q.impl == NULL) {
        /* Static storage: the queue lives for the life of the firmware (Rule 8.9 block scope). */
        static osal_queue_storage_t s_rx_q_storage;
        static uint8_t s_rx_q_buf[CAN_INV_RX_QUEUE_DEPTH * sizeof(can_inv_rx_item_t)];

        (void)osal_queue_create_static(&s_rx_q_storage, s_rx_q_buf, CAN_INV_RX_QUEUE_DEPTH,
                                      (uint32_t)sizeof(can_inv_rx_item_t), &s_rx_q);
    }
    s_rx_q_drops = 0u;
    s_eep_req_seq = 0u;
    s_eep_done_seq = 0u;
    s_eep_cancel_seq = 0u;
    (void)bsp_pd2_set_standby(true);
    s_core.initialised = true;
    core_publish(0u);
    if (s_hw_fault) {
        st = CAN_INV_ERR_NOT_CONFIGURED;
    } else if (configured) {
        st = CAN_INV_OK;
    } else {
        /* Not configured: monitoring mode. */
    }
    return st;
}

static void core_handle_rx(const can_inv_frame_t *frame, uint32_t now_ms)
{
    const can_inv_frame_t *f = frame;
    can_inv_state_msg_t msg;

    if (f != NULL) {
        can_inv_rx_kind_t kind = can_inv_codec_decode_rx(f, &msg);
        if (kind == CAN_INV_RX_STATE) {
            s_core.last_state = msg;
            s_core.last_rx_ms = now_ms;
            s_core.telem_seen = true;
            s_core.rx_count++;
        } else if ((kind == CAN_INV_RX_EEPROM_GET_RSP) && s_core.eep_waiting) {
            /* 0x01D seen for the outstanding request. Payload layout is not in
             * inverter-interface-facts.md (UNVERIFIED), so the value is not decoded. */
            s_eep_done_rsp = 1u;
            s_eep_done_seq = s_core.eep_handled_seq;
            s_core.eep_waiting = false;
        } else {
            /* Other classified or ignored frames. */
        }
    }
}

void can_inv_on_rx(const can_inv_frame_t *frame, uint32_t now_ms)
{
    core_handle_rx(frame, now_ms);
}

/* Bus-off detection, counting and recovery (RM0468 Rev 3 sections 61.4.1, 61.5.13).
 * On Bus_Off the hardware sets CCCR.INIT. The CPU clears INIT to start recovery; the
 * device then waits for 129 bus-idle sequences. TX stays blocked while PSR.BO = 1. */
static void core_bus_off_update(void)
{
    bool bo = drv_fdcan_bus_off();

    if (bo && (!s_core.bus_off)) {
        s_core.bus_off_count++;
        drv_fdcan_start_bus_off_recovery();
    } else if (bo && drv_fdcan_init_mode()) {
        /* INIT set again (for example re-entered Bus_Off): restart recovery. */
        drv_fdcan_start_bus_off_recovery();
    } else {
        /* No new Bus_Off entry. */
    }
    s_core.bus_off = bo;
}

/* Stale upstream source (architecture v1.5 section 12 and D6): once an upstream
 * refresh has been seen and none arrives for CAN_INV_DEFAULT_TIMEOUT_MS, request
 * Disable through safety_ctrl_request() and send CAN Disable, repeated every T_cmd
 * (CAN_INV_DEFAULT_CMD_PERIOD_MS) while the source stays stale.
 * In v1 the board does not repeat a command stream otherwise (section 14, D5). */
static void core_stale_upstream(uint32_t now_ms)
{
    if (s_core.upstream_seen &&
        ((uint32_t)(now_ms - s_core.upstream_ms) > CAN_INV_UPSTREAM_STALE_MS)) {
        if (!s_core.upstream_stale) {
            s_core.upstream_stale = true;
            s_core.stale_disable_sent = false;
            (void)safety_ctrl_request(SAFETY_REQ_DISABLE, SAFETY_SRC_INTERNAL);
        }
        if ((!s_core.stale_disable_sent) ||
            ((uint32_t)(now_ms - s_core.stale_disable_ms) >= CAN_INV_DEFAULT_CMD_PERIOD_MS)) {
            can_inv_frame_t f;
            (void)can_inv_codec_encode_disable(&f);
            if (drv_fdcan_send(&f) == DRV_FDCAN_OK) {
                s_core.stale_disable_sent = true;
                s_core.stale_disable_ms = now_ms;
            }
        }
    }
}

/* EEPROM get: send 0x01B for a new request when TX is allowed and ReadyToSwitch. */
static void core_eeprom_step(void)
{
    uint32_t req = s_eep_req_seq;

    if (s_core.eep_waiting && (s_eep_cancel_seq == s_core.eep_handled_seq)) {
        /* Service timed out after 0x01B was sent: retire the request. A late 0x01D
         * is ignored because eep_waiting is false. */
        s_core.eep_waiting = false;
        s_eep_done_rsp = 0u;
        s_eep_done_seq = s_core.eep_handled_seq;
    }
    if (req != s_core.eep_handled_seq) {
        can_inv_frame_t f;
        if (s_eep_cancel_seq == req) {
            s_core.eep_handled_seq = req;
            s_core.eep_waiting = false;
            s_eep_done_rsp = 0u;
            s_eep_done_seq = req;
        } else if (can_inv_codec_encode_eeprom_get((uint8_t)s_eep_field,
                                                  s_core.last_state.state, &f)) {
            if (drv_fdcan_send(&f) == DRV_FDCAN_OK) {
                s_core.eep_handled_seq = req;
                s_core.eep_waiting = true;
            }
        } else {
            /* Inverter no longer ReadyToSwitch: fail the request. */
            s_core.eep_handled_seq = req;
            s_eep_done_rsp = 0u;
            s_eep_done_seq = req;
        }
    }
}

/* Bus config request queued by service. Only can_inv applies it, and LV-off is
 * re-checked immediately before drv_fdcan_reconfigure() (WP4-02a, Lead ruling).
 * drv_fdcan_reconfigure() touches FDCAN1 registers only (WP4-08). */
static void core_bus_config_step(void)
{
    uint32_t req = s_cfg_req_seq;

    CAN_INV_DMB();

    if (req != s_cfg_done_seq) {
        can_inv_bit_timing_t timing;

        if (can_inv_bit_timing_lookup(s_cfg_bitrate, &timing) &&
            core_state_lv_off(safety_ctrl_get_state())) {
            s_core.configured = true;
            s_core.bitrate_bps = timing.bitrate_bps;
            if (drv_fdcan_reconfigure(&timing, false) != DRV_FDCAN_OK) {
                core_latch_hw_fault();
            }
        }
        s_cfg_done_seq = req;
    }
}

void can_inv_rx_isr(void)
{
    can_inv_rx_item_t item;
    uint32_t n = 0u;
    bool woken = false;

    while ((n < CAN_INV_RX_QUEUE_DEPTH) && drv_fdcan_rx_pop(&item.frame)) {
        item.rx_ms = osal_tick_ms();
        if (osal_queue_send_from_isr(s_rx_q, &item, &woken) != OSAL_OK) {
            s_rx_q_drops++;
        }
        n++;
    }
    drv_fdcan_rx_isr_clear();
}

void can_inv_err_isr(void)
{
    drv_fdcan_err_isr();
}

static void core_try_send(const can_inv_frame_t *f)
{
    (void)drv_fdcan_send(f);
}

void can_inv_cycle(uint32_t now_ms)
{
    can_inv_bus_inputs_t in;
    can_inv_bus_outputs_t out;
    const bool polled = core_state_allows_lv_active(safety_ctrl_get_state());
    can_inv_frame_t f;

    can_inv_rx_item_t item;
    uint32_t drained = 0u;

    /* Drain all frames queued by the RX ISR (bounded by the queue depth). */
    while ((drained < CAN_INV_RX_QUEUE_DEPTH) &&
           (osal_queue_recv(s_rx_q, &item, 0u) == OSAL_OK)) {
        core_handle_rx(&item.frame, item.rx_ms);
        drained++;
    }
    s_core.rx_dropped = s_rx_q_drops;

    core_bus_off_update();

    s_core.lv_effective = polled;

    in.configured = s_core.configured;
    in.lv_active = s_core.lv_effective;
    in.bus_off = s_core.bus_off;
    out.monitoring_mode = true;
    out.tx_allowed = false;
    out.transceiver_normal = false;
    can_inv_bus_silent_eval(&in, &out);

    (void)bsp_pd2_set_standby(!out.transceiver_normal);
    if (s_hw_fault) {
        /* Latched INIT timeout: never re-arm TX. */
        drv_fdcan_set_tx_allowed(false);
    } else {
        drv_fdcan_set_tx_allowed(out.tx_allowed);
    }

    if (can_inv_exchange_flag(&s_disable_req_in)) {
        s_core.disable_pending = true;
    }
    if (can_inv_exchange_flag(&s_clear_req_in)) {
        s_core.clear_pending = true;
    }
    /* encode_disable() fails only for a NULL pointer; f is local and non-NULL. */
    if (s_core.disable_pending && (!s_hw_fault)) {
        (void)can_inv_codec_encode_disable(&f);
        if (drv_fdcan_send(&f) == DRV_FDCAN_OK) {
            s_core.disable_pending = false;
        }
    }
    /* Clear Faults (0xFF) only for an explicit service request, only while safety_ctrl
     * is unlocked and in LV_ON, and only while telemetry is fresh and reports Faulted
     * (Lead ruling AC-W4-01 (2), WP4-04, WP4-07).
     * A request that no longer meets these conditions is dropped, never retried. */
    if (s_core.clear_pending) {
        if (safety_ctrl_get_status().unlocked &&
            (safety_ctrl_get_state() == SAFETY_STATE_LV_ON) &&
            core_telemetry_fresh(now_ms) &&
            can_inv_codec_encode_clear_faults(s_core.last_state.state, &f)) {
            core_try_send(&f);
        }
        s_core.clear_pending = false;
    }

    core_bus_config_step();
    core_stale_upstream(now_ms);
    core_eeprom_step();

    s_core.sequence++;
    if (!s_hw_fault) {
        core_supervision_checkin(s_core.sequence, now_ms);
    }
    /* Latched INIT timeout: check-ins stop permanently, as on the unbound path,
     * so the monitor sees a missed deadline (Lead ruling). */
    core_publish(now_ms);
}

void can_inv_note_upstream_activity(uint32_t now_ms)
{
    s_core.upstream_ms = now_ms;
    s_core.upstream_seen = true;
    s_core.upstream_stale = false;
}

uint32_t can_inv_sequence(void)
{
    return s_core.sequence;
}

uint32_t can_inv_tx_queued_count(void)
{
    return drv_fdcan_tx_count();
}

uint32_t can_inv_tx_eeprom_set_count(void)
{
    return drv_fdcan_tx_id_count(CAN_INV_ID_EEPROM_SET_LOCAL);
}

bool can_inv_lv_active_effective(void)
{
    return s_core.lv_effective;
}

/* ---------------- contract can_inv_if.h ---------------- */

can_inv_status_t can_inv_get_snapshot(can_inv_snapshot_t *out_snap)
{
    can_inv_status_t st = CAN_INV_ERR_PARAM;

    if (s_hw_fault) {
        /* Latched INIT timeout: the node is never usable (DEV-410). */
        st = CAN_INV_ERR_NOT_CONFIGURED;
    } else if (out_snap != NULL) {
        bool bus_off;

        if (core_read_published(out_snap, &bus_off)) {
            st = CAN_INV_OK;
        } else {
            /* Seqlock retries exhausted (WP4-09): error, telemetry reported not fresh. */
            st = CAN_INV_ERR_WRONG_STATE;
        }
        (void)bus_off;
    } else {
        /* NULL output: CAN_INV_ERR_PARAM. */
    }
    return st;
}

can_inv_status_t can_inv_request_disable(void)
{
    can_inv_status_t st = CAN_INV_ERR_NOT_CONFIGURED;

    can_inv_snapshot_t snap;
    bool bus_off;

    (void)core_read_published(&snap, &bus_off);
    (void)bus_off;
    if (s_hw_fault) {
        st = CAN_INV_ERR_NOT_CONFIGURED;
    } else if (snap.configured) {
        s_disable_req_in = true;
        CAN_INV_DMB();
        st = CAN_INV_OK;
    } else {
        /* Not configured: CAN_INV_ERR_NOT_CONFIGURED. */
    }
    return st;
}

can_inv_status_t can_inv_request_clear_faults(void)
{
    can_inv_status_t st = CAN_INV_ERR_NOT_CONFIGURED;

    can_inv_snapshot_t snap;
    bool bus_off;

    (void)core_read_published(&snap, &bus_off);
    (void)bus_off;
    if (s_hw_fault || (!snap.configured)) {
        st = CAN_INV_ERR_NOT_CONFIGURED;
    } else if ((!snap.telemetry_present) ||
               (snap.inv_state != CAN_INV_STATE_FAULTED) ||
               (safety_ctrl_get_state() != SAFETY_STATE_LV_ON) ||
               (!safety_ctrl_get_status().unlocked)) {
        /* Explicit command accepted only while safety_ctrl is unlocked and in LV_ON,
         * with fresh telemetry reporting Faulted (Lead ruling AC-W4-01 (2), WP4-07).
         * The cycle re-checks before TX. A seqlock read that exhausts its retries
         * reports telemetry not fresh (WP4-09). */
        st = CAN_INV_ERR_WRONG_STATE;
    } else {
        s_clear_req_in = true;
        CAN_INV_DMB();
        st = CAN_INV_OK;
    }
    return st;
}

can_inv_status_t can_inv_eeprom_get(uint8_t field_id,
                                    int32_t *out_value,
                                    uint32_t timeout_ms)
{
    can_inv_status_t st;
    can_inv_snapshot_t snap;
    bool bus_off;

    /* Timeout must be in 1..CAN_INV_EEPROM_MAX_TIMEOUT_MS (100 ms, KC-04 / CD-14). */
    if (s_hw_fault) {
        /* Latched INIT timeout: the node is never usable (DEV-410). */
        st = CAN_INV_ERR_NOT_CONFIGURED;
    } else if ((out_value == NULL) || (timeout_ms == 0u) ||
        (timeout_ms > CAN_INV_EEPROM_MAX_TIMEOUT_MS)) {
        st = CAN_INV_ERR_PARAM;
    } else {
        (void)core_read_published(&snap, &bus_off);
    if (!snap.configured) {
        st = CAN_INV_ERR_NOT_CONFIGURED;
    } else if ((!snap.telemetry_present) ||
               (snap.inv_state != CAN_INV_STATE_READY_TO_SWITCH)) {
        st = CAN_INV_ERR_WRONG_STATE;
    } else if (bus_off) {
        st = CAN_INV_ERR_BUS_OFF;
    } else if (s_eep_req_seq != s_eep_done_seq) {
        st = CAN_INV_ERR_QUEUE_FULL; /* a request is still outstanding */
    } else {
        uint32_t seq = s_eep_req_seq + 1u;
        uint32_t start = osal_tick_ms();
        uint32_t wake = start;

        s_eep_field = (uint32_t)field_id;
        s_eep_req_seq = seq;
        /* Bounded wait: at most timeout_ms iterations of a 1 ms delay, and the
         * elapsed-time check. Never OSAL_WAIT_FOREVER. */
        while ((s_eep_done_seq != seq) &&
               ((uint32_t)(osal_tick_ms() - start) < timeout_ms)) {
            (void)osal_delay_until_ms(&wake, 1u);
        }
        if (s_eep_done_seq != seq) {
            s_eep_cancel_seq = seq;
            st = CAN_INV_ERR_TIMEOUT;
        } else if (s_eep_done_rsp != 0u) {
            /* 0x01D received, but its payload layout is not documented in
             * inverter-interface-facts.md (UNVERIFIED). No value is written. */
            st = CAN_INV_ERR_UNSUPPORTED;
        } else {
            st = CAN_INV_ERR_WRONG_STATE;
        }
    }
    }
    return st;
}

can_inv_status_t can_inv_eeprom_set(uint8_t field_id,
                                    int32_t value,
                                    uint32_t timeout_ms)
{
    /* CD-04: always unsupported in v1; never transmits 0x01A.
     * Latched INIT timeout: CAN_INV_ERR_NOT_CONFIGURED (DEV-410). */
    can_inv_status_t st = CAN_INV_ERR_UNSUPPORTED;

    (void)field_id;
    (void)value;
    (void)timeout_ms;
    if (s_hw_fault) {
        st = CAN_INV_ERR_NOT_CONFIGURED;
    }
    return st;
}

can_inv_status_t can_inv_set_bus_config(const can_inv_bus_cfg_t *cfg, bool lv_is_off)
{
    can_inv_status_t st;
    can_inv_bit_timing_t timing;

    if (s_hw_fault) {
        /* Latched INIT timeout: the node is never usable (DEV-410). */
        st = CAN_INV_ERR_NOT_CONFIGURED;
    } else if ((cfg == NULL) ||
        ((lv_is_off) && (!cfg->fd_enable) &&
         (!can_inv_bit_timing_lookup((uint32_t)cfg->bitrate_bps, &timing)))) {
        st = CAN_INV_ERR_PARAM;
    } else if ((!lv_is_off) || (!core_state_lv_off(safety_ctrl_get_state()))) {
        /* Contract can_inv_if.h: WP4 also cross-checks safety_ctrl_get_state(). */
        st = CAN_INV_ERR_LV_NOT_OFF;
    } else if (cfg->fd_enable) {
        st = CAN_INV_ERR_UNSUPPORTED; /* FD compiled in but disabled in v1 (section 14) */
    } else if (s_cfg_req_seq != s_cfg_done_seq) {
        st = CAN_INV_ERR_QUEUE_FULL; /* previous request not yet retired by can_inv */
    } else {
        /* Service only queues. can_inv applies it and re-checks LV-off right before
         * drv_fdcan_reconfigure() (Lead ruling, WP4-02a). CAN_INV_OK means accepted. */
        s_cfg_bitrate = timing.bitrate_bps;
        CAN_INV_DMB(); /* bitrate visible before the request sequence */
        s_cfg_req_seq = s_cfg_req_seq + 1u;
        st = CAN_INV_OK;
    }
    return st;
}

can_inv_bind_status_t can_inv_bind_supervision_handle(const supervision_handle_t *handle)
{
    can_inv_bind_status_t st;

    if (handle == NULL) {
        st = CAN_INV_BIND_ERR_NULL;
    } else if (handle->slot_token == 0u) {
        st = CAN_INV_BIND_ERR_INVALID;
    } else if (osal_scheduler_started()) {
        st = CAN_INV_BIND_ERR_SCHEDULER_STARTED;
    } else if (s_sup_bound) {
        st = CAN_INV_BIND_ERR_ALREADY_BOUND;
    } else {
        s_sup_handle = *handle;
        s_sup_bound = true;
        st = CAN_INV_BIND_OK;
    }
    return st;
}

uint32_t can_inv_rx_queue_drops(void)
{
    return s_rx_q_drops;
}

bool can_inv_upstream_stale(void)
{
    return s_core.upstream_stale;
}

uint32_t can_inv_supervision_checkin_failures(void)
{
    return s_sup_checkin_failures;
}

#if defined(CAN_INV_HOST_TEST)
/* Host unit-test hook only: models a reset, which is the only thing that clears the
 * latched INIT timeout fault. Not compiled on target. */
void can_inv_test_reset_hw_fault(void)
{
    s_hw_fault = false;
    s_test_hw_fault_reset_pending = true;
}
#endif

#if defined(CAN_INV_HOST_TEST)
/* Host unit-test hook only: forgets the bound handle so the unbound and
 * rejected check-in paths can be exercised. Not compiled on target. */
void can_inv_test_unbind_supervision(void)
{
    s_sup_bound = false;
    s_sup_handle.slot_token = 0u;
}
#endif
