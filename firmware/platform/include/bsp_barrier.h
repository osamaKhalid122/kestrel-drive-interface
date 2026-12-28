#ifndef KDI1_BSP_BARRIER_H
#define KDI1_BSP_BARRIER_H

/*
 * KDI-1 WP1 Memory & Instruction Barrier Helpers (ARMv7-M / Cortex-M7)
 *
 * Citations:
 *   - ARMv7-M Architecture Reference Manual (DDI0403E) Section A3.7.3:
 *       * DMB SY: Data Memory Barrier (orders explicit memory accesses across
 *         the barrier; used for SPSC ring producer/consumer indices per WP6-01
 *         and seqlock snapshots per WP3/WP7).
 *       * DSB SY: Data Synchronization Barrier (completes all explicit memory
 *         accesses before continuing; required around MPU updates per B3.5.5).
 *       * ISB SY: Instruction Synchronization Barrier (flushes Cortex-M7
 *         pipeline after MPU/SCB/CONTROL changes).
 *   - MISRA C:2012 Dir 4.3 / Rule 1.2 (DEV-102): Target assembly barriers are
 *     encapsulated in single-line inline wrappers under PLATFORM_TARGET_STM32H7.
 */

static inline void bsp_dmb(void)
{
#if defined(PLATFORM_TARGET_STM32H7)
    __asm volatile("dmb sy" : : : "memory");
#else
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
#endif
}

static inline void bsp_dsb(void)
{
#if defined(PLATFORM_TARGET_STM32H7)
    __asm volatile("dsb sy" : : : "memory");
#else
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
#endif
}

static inline void bsp_isb(void)
{
#if defined(PLATFORM_TARGET_STM32H7)
    __asm volatile("isb sy" : : : "memory");
#else
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
#endif
}

#endif /* KDI1_BSP_BARRIER_H */
