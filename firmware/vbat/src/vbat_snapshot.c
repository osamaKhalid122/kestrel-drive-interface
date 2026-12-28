#include <stdint.h>
#include "vbat_internal.h"

/*
 * Single-writer seqlock (KC-01: no osal_critical_enter/exit in unprivileged code).
 * The sequence counter is even when stable and odd while the writer updates.
 * Aligned 32-bit accesses are single-copy atomic on Cortex-M7 (ARMv7-M).
 * Ordering: volatile accesses plus an explicit DMB on both writer and reader sides
 * (Lead ruling 6). DMB: PM0253 Rev 6 section 3.12.3 p.177; CMSIS intrinsic __DMB():
 * PM0253 Rev 6 "CMSIS functions" p.61. Cortex-M7 can reorder memory accesses
 * (PM0253 Rev 6 section 2.3.4 p.33). On the host build DMB does not exist, so a
 * compiler barrier stands in.
 */
static void vbat_barrier(void)
{
#if defined(__arm__) || defined(__ARM_ARCH)
    /* DEV-301: inline DMB (also a compiler barrier via the memory clobber). */
    __asm__ volatile ("dmb" ::: "memory");
#else
    /* DEV-301: host compiler barrier. */
    __asm__ volatile ("" ::: "memory");
#endif
}

void vbat_seq_write_begin(volatile uint32_t *seq)
{
    *seq = *seq + 1u;
    vbat_barrier();
}

void vbat_seq_write_end(volatile uint32_t *seq)
{
    vbat_barrier();
    *seq = *seq + 1u;
}

bool vbat_seq_read_begin(const volatile uint32_t *seq, uint32_t *start)
{
    const uint32_t s = *seq;
    *start = s;
    vbat_barrier();
    return ((s & 1u) == 0u);
}

bool vbat_seq_read_retry(const volatile uint32_t *seq, uint32_t start)
{
    uint32_t end;
    vbat_barrier();
    end = *seq;
    return (end != start);
}
