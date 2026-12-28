#include "bsp_verdict_q.h"
#include "bsp_barrier.h"
#include "bsp_config.h"
#include <stddef.h>
#include <string.h>

/*
 * KDI-1 WP1 Static Monitor Verdict Queue (depth 4) & Seqlock RO Status Snapshot
 *
 * Citations:
 *   - Architecture v1.5 Section 3, 11.1, 11.3, 11.6 (TSR-18); WP2-ED-25 & WP2-ED-27.
 *   - Contracts v1.2 supervision_if.h (AC-W1-01 / WP1-01): queues supervision_verdict_t;
 *     both push AND pop reject non-canonical pass_enc.
 *   - WP1-P2-02: push/pop (including FAIL-overwrite) execute inside a PRIMASK save/restore
 *     critical section (safe for task-to-task and ISR-safe if ever invoked from ISR;
 *     Contracts v1.2 removed public osal_critical_*). Snapshot writer & reader bracket
 *     s_snap.seq with bsp_dmb() (ARMv7-M Sec A3.7.3).
 */

#if defined(PLATFORM_TARGET_STM32H7)
#define KDI1_SEC_VERDICT_Q __attribute__((section(".mon_verdict_queue")))
#define KDI1_SEC_SNAPSHOT  __attribute__((section(".safety_snapshot")))
#else
#define KDI1_SEC_VERDICT_Q
#define KDI1_SEC_SNAPSHOT
#endif

typedef struct {
    supervision_verdict_t items[BSP_VERDICT_Q_DEPTH];
    uint32_t              head;
    uint32_t              tail;
    uint32_t              count;
} bsp_verdict_q_state_t;

typedef struct {
    volatile uint32_t seq;
    uint32_t          len;
    uint8_t           buf[BSP_SNAPSHOT_MAX_BYTES];
} bsp_snapshot_state_t;

static bsp_verdict_q_state_t s_vq   KDI1_SEC_VERDICT_Q;
static bsp_snapshot_state_t  s_snap KDI1_SEC_SNAPSHOT;

#if defined(KDI1_PLATFORM_TEST_HOOKS)
static uint32_t s_snap_tear_count   = 0u;
static uint32_t s_vq_crit_entries   = 0u;
static uint32_t s_vq_crit_exits     = 0u;
static uint32_t s_vq_dmb_count      = 0u;
static uint32_t s_vq_dmb_seq_log[8];
static uint32_t s_vq_dmb_log_idx    = 0u;

void bsp_verdict_q_test_corrupt_slot(uint32_t slot, uint32_t bad_pass_enc);
void bsp_snapshot_test_set_tear_count(uint32_t count);
void bsp_snapshot_test_force_odd_seq(bool odd);
void bsp_verdict_q_test_reset_counters(void);
uint32_t bsp_verdict_q_test_get_crit_entries(void);
uint32_t bsp_verdict_q_test_get_crit_exits(void);
uint32_t bsp_verdict_q_test_get_dmb_count(void);
uint32_t bsp_verdict_q_test_get_dmb_seq(uint32_t idx);

void bsp_verdict_q_test_corrupt_slot(uint32_t slot, uint32_t bad_pass_enc)
{
    if (slot < BSP_VERDICT_Q_DEPTH) {
        s_vq.items[slot].pass_enc = bad_pass_enc;
    }
}

void bsp_snapshot_test_set_tear_count(uint32_t count)
{
    s_snap_tear_count = count;
}

void bsp_snapshot_test_force_odd_seq(bool odd)
{
    if (odd) {
        s_snap.seq |= 1u;
    } else {
        s_snap.seq &= ~1u;
    }
}

void bsp_verdict_q_test_reset_counters(void)
{
    s_vq_crit_entries = 0u;
    s_vq_crit_exits   = 0u;
    s_vq_dmb_count    = 0u;
    s_vq_dmb_log_idx  = 0u;
    (void)memset(s_vq_dmb_seq_log, 0, sizeof(s_vq_dmb_seq_log));
}

uint32_t bsp_verdict_q_test_get_crit_entries(void) { return s_vq_crit_entries; }
uint32_t bsp_verdict_q_test_get_crit_exits(void)   { return s_vq_crit_exits; }
uint32_t bsp_verdict_q_test_get_dmb_count(void)    { return s_vq_dmb_count; }
uint32_t bsp_verdict_q_test_get_dmb_seq(uint32_t idx)
{
    return (idx < 8u) ? s_vq_dmb_seq_log[idx] : 0u;
}
#endif

static uint32_t vq_primask_save_disable(void)
{
#if defined(PLATFORM_TARGET_STM32H7)
    uint32_t pm = 0u;
    /* DEV-102: ARMv7-M PRIMASK save & disable (ISR-safe critical section) */
    __asm volatile ("mrs %0, primask\n\tcpsid i" : "=r" (pm) :: "memory");
    return pm;
#else
#if defined(KDI1_PLATFORM_TEST_HOOKS)
    s_vq_crit_entries++;
#endif
    return 0u;
#endif
}

static void vq_primask_restore(uint32_t pm)
{
#if defined(PLATFORM_TARGET_STM32H7)
    __asm volatile ("msr primask, %0" :: "r" (pm) : "memory");
    (void)pm;
#else
    (void)pm;
#if defined(KDI1_PLATFORM_TEST_HOOKS)
    s_vq_crit_exits++;
#endif
#endif
}

static void snap_dmb(void)
{
    bsp_dmb();
#if defined(KDI1_PLATFORM_TEST_HOOKS)
    s_vq_dmb_count++;
    if (s_vq_dmb_log_idx < 8u) {
        s_vq_dmb_seq_log[s_vq_dmb_log_idx] = s_snap.seq;
        s_vq_dmb_log_idx++;
    }
#endif
}

static bool is_canonical_pass_enc(uint32_t val)
{
    return (val == SUPERVISION_PASS_ENC_TRUE) || (val == SUPERVISION_PASS_ENC_FALSE);
}

void bsp_verdict_q_init(void)
{
    uint32_t pm = vq_primask_save_disable();
    (void)memset(&s_vq, 0, sizeof(s_vq));
    vq_primask_restore(pm);
}

bool bsp_verdict_q_push(const supervision_verdict_t *item)
{
    bool ok = false;

    if ((item != NULL) && is_canonical_pass_enc(item->pass_enc)) {
        bool is_fail = (item->pass_enc != SUPERVISION_PASS_ENC_TRUE) ||
                       (item->failed_safety_mask != SUPERVISION_MASK_NONE);
        uint32_t pm = vq_primask_save_disable();
        if (s_vq.count < BSP_VERDICT_Q_DEPTH) {
            s_vq.items[s_vq.tail] = *item;
            s_vq.tail = (s_vq.tail + 1u) % BSP_VERDICT_Q_DEPTH;
            s_vq.count++;
            ok = true;
        } else if (is_fail) {
            /* Lead ask-2zuzoa (AC-W7-03): FAIL is never dropped; overwrite OLDEST entry */
            s_vq.head = (s_vq.head + 1u) % BSP_VERDICT_Q_DEPTH;
            s_vq.items[s_vq.tail] = *item;
            s_vq.tail = (s_vq.tail + 1u) % BSP_VERDICT_Q_DEPTH;
            ok = true;
        } else {
            /* Queue full and incoming verdict is PASS: drop PASS (ok stays false) */
        }
        vq_primask_restore(pm);
    }
    return ok;
}

bool bsp_verdict_q_pop(supervision_verdict_t *out)
{
    bool ok = false;

    if (out != NULL) {
        uint32_t pm = vq_primask_save_disable();
        if (s_vq.count > 0u) {
            supervision_verdict_t candidate = s_vq.items[s_vq.head];
            s_vq.head = (s_vq.head + 1u) % BSP_VERDICT_Q_DEPTH;
            s_vq.count--;

            if (is_canonical_pass_enc(candidate.pass_enc)) {
                *out = candidate;
                ok = true;
            }
        }
        vq_primask_restore(pm);
    }
    return ok;
}

void bsp_snapshot_init(void)
{
    (void)memset(&s_snap, 0, sizeof(s_snap));
}

bool bsp_snapshot_write(const void *src, size_t len)
{
    bool ok = false;

    if ((src != NULL) && (len > 0u) && (len <= BSP_SNAPSHOT_MAX_BYTES)) {
        s_snap.seq = s_snap.seq + 1u;
        snap_dmb();
        (void)memcpy(s_snap.buf, src, len);
        s_snap.len = (uint32_t)len;
        snap_dmb();
        s_snap.seq = s_snap.seq + 1u;
        ok = true;
    }
    return ok;
}

bool bsp_snapshot_read(void *dst, size_t len, uint32_t max_retries)
{
    bool ok = false;

    if ((dst != NULL) && (len > 0u) && (len <= BSP_SNAPSHOT_MAX_BYTES) &&
        (max_retries > 0u) && (s_snap.len == (uint32_t)len)) {
        for (uint32_t attempt = 0u; attempt < max_retries; attempt++) {
            uint32_t seq1 = s_snap.seq;
            snap_dmb();
#if defined(KDI1_PLATFORM_TEST_HOOKS)
            if (s_snap_tear_count > 0u) {
                s_snap_tear_count--;
                s_snap.seq = s_snap.seq + 2u;
            }
#endif
            if ((seq1 & 1u) == 0u) {
                (void)memcpy(dst, s_snap.buf, len);
                snap_dmb();
                uint32_t seq2 = s_snap.seq;
                if (seq1 == seq2) {
                    ok = true;
                    break;
                }
            }
        }
    }
    return ok;
}
