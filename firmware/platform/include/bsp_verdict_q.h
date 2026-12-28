#ifndef KDI1_BSP_VERDICT_Q_H
#define KDI1_BSP_VERDICT_Q_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "supervision_if.h"

/*
 * KDI-1 WP1 Static Monitor Verdict Queue (depth 4) & RO Status Snapshot Seqlock
 *
 * Citations:
 *   - Architecture v1.5 Section 3, 11.1, 11.3, 11.6 (TSR-18); WP2-ED-25 & WP2-ED-27.
 *   - Lead rulings ask-jfvwka & ask-dsi6ja (WP1-01 / AC-W1-01, Contracts v1.2):
 *       * Queues the single canonical supervision_verdict_t from supervision_if.h.
 *       * Header dependency runs strictly WP1 -> contracts.
 *       * pass_enc MUST be strictly SUPERVISION_PASS_ENC_TRUE (0xA5A55A5Au) or
 *         SUPERVISION_PASS_ENC_FALSE (0x3C3CC3C3u). Both push AND pop reject any
 *         non-canonical value (push does not enqueue; pop treats storage as corrupt).
 *       * Consumer (WP2 safety_ctrl) drains ALL queued items every cycle; any FAIL
 *         or non-canonical item latches a fail; newest canonical PASS must satisfy
 *         (uint32_t)(now_ms - timestamp_ms) <= SUPERVISION_VERDICT_MAX_AGE_MS (150 ms).
 */

#define BSP_VERDICT_Q_DEPTH        (SUPERVISION_VERDICT_QUEUE_DEPTH)
#define BSP_SNAPSHOT_MAX_BYTES     (128u)

/* @context Privileged pre-scheduler init only. */
void bsp_verdict_q_init(void);

/* @context Unprivileged monitor task (producer). Rejects non-canonical pass_enc. Non-blocking, O(1). */
bool bsp_verdict_q_push(const supervision_verdict_t *item);

/* @context Unprivileged safety_ctrl task (consumer). Drain ALL items per cycle; rejects corrupt pass_enc. */
bool bsp_verdict_q_pop(supervision_verdict_t *out);

/* @context Privileged pre-scheduler init only. */
void bsp_snapshot_init(void);

/* @context Unprivileged safety_ctrl task (sole writer). Seqlock write protocol. Non-blocking, O(len). */
bool bsp_snapshot_write(const void *src, size_t len);

/* @context Any unprivileged reader task (RO MPU access). Bounded by max_retries. Non-blocking. */
bool bsp_snapshot_read(void *dst, size_t len, uint32_t max_retries);


#if (defined(KDI1_TEST_HOOKS) || defined(KDI1_PLATFORM_TEST_HOOKS)) && defined(BUILD_PROFILE_RELEASE)
#error "WP1-P2-06: Test hook defines (KDI1_TEST_HOOKS / KDI1_PLATFORM_TEST_HOOKS) are forbidden in RELEASE builds"
#endif

#endif /* KDI1_BSP_VERDICT_Q_H */
