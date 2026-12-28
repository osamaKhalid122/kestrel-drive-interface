#ifndef KDI1_BSP_IWDG_H
#define KDI1_BSP_IWDG_H

#include <stdbool.h>
#include <stdint.h>
#include "bsp_config.h"

/*
 * KDI-1 WP1 Independent Watchdog (IWDG1) Window Driver & Math
 *
 * Citations:
 *   - RM0468 Rev 3 Table 7: IWDG1 base address 0x58004800.
 *   - RM0468 Rev 3 Section 50.3.4 & 50.4 (p.1933-1943):
 *       KR (0x00): 0xCCCC start, 0x5555 unlock, 0xAAAA reload.
 *       PR (0x04): 0x3 = /32 prescaler.
 *       RLR (0x08): 199u -> 200 ticks.
 *       SR (0x0C): PVU (bit 0), RVU (bit 1), WVU (bit 2).
 *       WINR (0x10): 12-bit window (reset 0x0FFF = disabled); writing WINR
 *         automatically reloads the counter (written AFTER startup self-tests
 *         and IMMEDIATELY BEFORE scheduler start; architecture v1.3 AC-06).
 *   - RM0468 Rev 3 p.3233: DBGMCU_APB4FZ1 at 0x5C001054 (0x5C001000 + 0x054),
 *     bit 18 (DBG_IWDG1). Debug freeze permitted in DEBUG builds ONLY (AC-04).
 *   - DS13313 Rev 5 Table 38 (p.117): LSI frequency across TJ = -40..125 C:
 *     f_LSI_min = 29,400 Hz, f_LSI_typ = 32,000 Hz, f_LSI_max = 33,600 Hz.
 */

#ifndef PLATFORM_IWDG_DEBUG_FREEZE
#define PLATFORM_IWDG_DEBUG_FREEZE (0)
#endif

#if (PLATFORM_IWDG_DEBUG_FREEZE != 0) && !defined(BUILD_PROFILE_DEBUG)
#error "PLATFORM_IWDG_DEBUG_FREEZE is forbidden in RELEASE builds (AC-04 / WP2-ED-24)"
#endif

#define BSP_IWDG1_BASE_ADDR         (0x58004800u)
#define BSP_DBGMCU_APB4FZ1_ADDR     (0x5C001054u)
#define BSP_DBGMCU_APB4FZ1_IWDG1    (0x00040000u) /* Bit 18 */

#define BSP_IWDG_KEY_RELOAD         (0x0000AAAAu)
#define BSP_IWDG_KEY_UNLOCK         (0x00005555u)
#define BSP_IWDG_KEY_START          (0x0000CCCCu)

#define BSP_IWDG_PR_DIV32           (3u)   /* RM0468 Section 50.4.2: /32 */
#define BSP_IWDG_PRESCALER_VAL      (32u)
#define BSP_IWDG_RLR_VAL            (199u) /* 200 ticks: 190.5 ms min / 200 ms typ / 217.7 ms max */
#define BSP_IWDG_WINR_MAX           (0x0FFFu)
#define BSP_IWDG_SR_BUSY_Msk        (0x00000007u) /* PVU | RVU | WVU */
#define BSP_IWDG_SR_POLL_TIMEOUT    (100000u)     /* UNVERIFIED on silicon */

/* DS13313 Rev 5 Table 38 (p.117): LSI tolerance across TJ = -40..125 C */
#define BSP_LSI_MIN_HZ              (29400u)
#define BSP_LSI_TYP_HZ              (32000u)
#define BSP_LSI_MAX_HZ              (33600u)

/* Architecture v1.3 Section 13: 50 ms nominal refresh cadence, ~25 ms closed window */
#define BSP_IWDG_CLOSED_WIN_TYP_MS  (25u)
#define BSP_IWDG_REFRESH_CADENCE_MS (50u)

typedef struct {
    volatile uint32_t KR;   /* 0x00 */
    volatile uint32_t PR;   /* 0x04 */
    volatile uint32_t RLR;  /* 0x08 */
    volatile uint32_t SR;   /* 0x0C */
    volatile uint32_t WINR; /* 0x10 */
} bsp_iwdg_regs_t;

typedef struct {
    uint32_t winr;
    uint32_t timeout_min_ms;
    uint32_t timeout_typ_ms;
    uint32_t timeout_max_ms;
    uint32_t closed_win_min_ms;
    uint32_t closed_win_typ_ms;
    uint32_t closed_win_max_ms;
} bsp_iwdg_window_t;

bool bsp_iwdg_compute_window(uint32_t rlr,
                             uint32_t prescaler,
                             uint32_t lsi_min_hz,
                             uint32_t lsi_typ_hz,
                             uint32_t lsi_max_hz,
                             uint32_t closed_typ_ms,
                             uint32_t refresh_ms,
                             bsp_iwdg_window_t *out);

bool bsp_iwdg_init_regs(bsp_iwdg_regs_t *iwdg, uint32_t pr_code, uint32_t rlr, uint32_t winr);
void bsp_iwdg_refresh_regs(bsp_iwdg_regs_t *iwdg);

#if defined(PLATFORM_TARGET_STM32H7)
bool bsp_iwdg_init_window_before_scheduler(void);
#endif

#endif /* KDI1_BSP_IWDG_H */
