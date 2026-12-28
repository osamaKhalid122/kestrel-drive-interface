#include "bsp_iwdg.h"
#include <stddef.h>

#if defined(BUILD_PROFILE_RELEASE) && (defined(KDI1_TEST_HOOKS) || defined(KDI1_PLATFORM_TEST_HOOKS))
#error "Test hooks MUST NOT be enabled in BUILD_PROFILE_RELEASE (WP1-P2-06)"
#endif

#if defined(KDI1_PLATFORM_TEST_HOOKS)
static uint32_t s_iwdg_sr_clear_after = 0u;
void bsp_iwdg_test_set_sr_clear_after(uint32_t polls);
void bsp_iwdg_test_set_sr_clear_after(uint32_t polls)
{
    s_iwdg_sr_clear_after = polls;
}
#endif

static bool wait_iwdg_sr_clear(const bsp_iwdg_regs_t *iwdg)
{
    bool ready = false;

    for (uint32_t i = 0u; i < BSP_IWDG_SR_POLL_TIMEOUT; i++) {
#if defined(KDI1_PLATFORM_TEST_HOOKS)
        if (s_iwdg_sr_clear_after > 0u) {
            if (i >= s_iwdg_sr_clear_after) {
                ready = true;
                break;
            }
            continue;
        }
#endif
        if ((iwdg->SR & BSP_IWDG_SR_BUSY_Msk) == 0u) {
            ready = true;
            break;
        }
    }
    return ready;
}

KDI1_PRIV_FUNC bool bsp_iwdg_compute_window(uint32_t rlr,
                                            uint32_t prescaler,
                                            uint32_t lsi_min_hz,
                                            uint32_t lsi_typ_hz,
                                            uint32_t lsi_max_hz,
                                            uint32_t closed_typ_ms,
                                            uint32_t refresh_ms,
                                            bsp_iwdg_window_t *out)
{
    bool ok = false;

    if ((out != NULL) && (rlr > 0u) && (rlr <= BSP_IWDG_WINR_MAX) &&
        (prescaler > 0u) && (lsi_min_hz > 0u) &&
        (lsi_min_hz <= lsi_typ_hz) && (lsi_typ_hz <= lsi_max_hz) &&
        (closed_typ_ms > 0u) && (refresh_ms > closed_typ_ms)) {

        uint64_t ticks_total = (uint64_t)rlr + 1u;
        uint64_t closed_ticks = ((uint64_t)closed_typ_ms * (uint64_t)lsi_typ_hz) /
                                ((uint64_t)prescaler * 1000u);

        if ((closed_ticks > 0u) && (closed_ticks < (uint64_t)rlr)) {
            uint32_t winr = rlr - (uint32_t)closed_ticks;

            /* Compute worst-case ms bounds using integer arithmetic (no floats) */
            uint32_t to_min = (uint32_t)((ticks_total * (uint64_t)prescaler * 1000u) / (uint64_t)lsi_max_hz);
            uint32_t to_typ = (uint32_t)((ticks_total * (uint64_t)prescaler * 1000u) / (uint64_t)lsi_typ_hz);
            uint32_t to_max = (uint32_t)((ticks_total * (uint64_t)prescaler * 1000u) / (uint64_t)lsi_min_hz);

            uint32_t cw_min = (uint32_t)((closed_ticks * (uint64_t)prescaler * 1000u) / (uint64_t)lsi_max_hz);
            uint32_t cw_typ = (uint32_t)((closed_ticks * (uint64_t)prescaler * 1000u) / (uint64_t)lsi_typ_hz);
            /* Round up worst-case max closed window by +1 ms for conservative safety check */
            uint32_t cw_max = (uint32_t)(((closed_ticks * (uint64_t)prescaler * 1000u) + ((uint64_t)lsi_min_hz - 1u)) /
                                         (uint64_t)lsi_min_hz);

            /* Safety invariant: refresh_ms must lie strictly inside (cw_max, to_min) */
            if ((cw_max < refresh_ms) && (refresh_ms < to_min)) {
                out->winr              = winr;
                out->timeout_min_ms    = to_min;
                out->timeout_typ_ms    = to_typ;
                out->timeout_max_ms    = to_max;
                out->closed_win_min_ms = cw_min;
                out->closed_win_typ_ms = cw_typ;
                out->closed_win_max_ms = cw_max;
                ok = true;
            }
        }
    }
    return ok;
}

KDI1_PRIV_FUNC bool bsp_iwdg_init_regs(bsp_iwdg_regs_t *iwdg,
                                       uint32_t pr_code,
                                       uint32_t rlr,
                                       uint32_t winr)
{
    bool ok = false;

    if ((iwdg != NULL) && (pr_code <= 7u) && (rlr > 0u) &&
        (rlr <= BSP_IWDG_WINR_MAX) && (winr < rlr)) {
        /* RM0468 Rev 3 Section 50.3.4 window configuration sequence:
         *   1. KR = 0xCCCC (start)
         *   2. KR = 0x5555 (enable PR/RLR/WINR write access)
         *   3. PR = pr_code; RLR = rlr
         *   4. Wait SR == 0 (PVU/RVU/WVU clear)
         *   5. WINR = winr (automatically reloads counter; called right before scheduler start) */
        iwdg->KR  = BSP_IWDG_KEY_START;
        iwdg->KR  = BSP_IWDG_KEY_UNLOCK;
        iwdg->PR  = pr_code;
        iwdg->RLR = rlr;

        if (wait_iwdg_sr_clear(iwdg)) {
            iwdg->WINR = winr;
            ok = wait_iwdg_sr_clear(iwdg);
        }
    }
    return ok;
}

KDI1_PRIV_FUNC void bsp_iwdg_refresh_regs(bsp_iwdg_regs_t *iwdg)
{
    if (iwdg != NULL) {
        iwdg->KR = BSP_IWDG_KEY_RELOAD;
    }
}

#if defined(PLATFORM_TARGET_STM32H7)
KDI1_PRIV_FUNC bool bsp_iwdg_init_window_before_scheduler(void)
{
    bool ok = false;
    bsp_iwdg_window_t win;

#if (PLATFORM_IWDG_DEBUG_FREEZE != 0)
    /* AC-04: Freeze IWDG1 under debugger in DEBUG builds ONLY (RM0468 p.3233) */
    volatile uint32_t *dbgmcu_apb4fz1 = (volatile uint32_t *)BSP_DBGMCU_APB4FZ1_ADDR;
    *dbgmcu_apb4fz1 |= BSP_DBGMCU_APB4FZ1_IWDG1;
#endif

    if (bsp_iwdg_compute_window(BSP_IWDG_RLR_VAL, BSP_IWDG_PRESCALER_VAL,
                                BSP_LSI_MIN_HZ, BSP_LSI_TYP_HZ, BSP_LSI_MAX_HZ,
                                BSP_IWDG_CLOSED_WIN_TYP_MS, BSP_IWDG_REFRESH_CADENCE_MS, &win)) {
        /* MISRA Rule 11.4 deviation DEV-101: MMIO base address from RM0468 Table 7 */
        bsp_iwdg_regs_t *iwdg = (bsp_iwdg_regs_t *)BSP_IWDG1_BASE_ADDR;
        ok = bsp_iwdg_init_regs(iwdg, BSP_IWDG_PR_DIV32, BSP_IWDG_RLR_VAL, win.winr);
    }
    return ok;
}
#endif
