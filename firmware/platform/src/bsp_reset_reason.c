#include "bsp_reset_reason.h"
#include "bsp_svc.h"
#include "bsp_config.h"
#include <stddef.h>

static bsp_reset_reason_t s_captured_reason = {
    0u, false, false, false, false, false, false, false, false
};

static bsp_reset_reason_t decode_rsr(uint32_t raw)
{
    bsp_reset_reason_t r;

    r.raw_rsr = raw;
    r.iwdg1   = ((raw & BSP_RCC_RSR_IWDG1_Msk) != 0u);
    r.wwdg1   = ((raw & BSP_RCC_RSR_WWDG1_Msk) != 0u);
    r.sft     = ((raw & BSP_RCC_RSR_SFT_Msk)   != 0u);
    r.por     = ((raw & BSP_RCC_RSR_POR_Msk)   != 0u);
    r.bor     = ((raw & BSP_RCC_RSR_BOR_Msk)   != 0u);
    r.pin     = ((raw & BSP_RCC_RSR_PIN_Msk)   != 0u);
    r.lpwr    = ((raw & BSP_RCC_RSR_LPWR_Msk)  != 0u);
    r.cpu     = ((raw & BSP_RCC_RSR_CPU_Msk)   != 0u);
    return r;
}

KDI1_PRIV_FUNC bool bsp_reset_reason_capture_regs(volatile uint32_t *rcc_rsr,
                                                  bsp_reset_reason_t *out)
{
    bool ok = false;

    if (rcc_rsr != NULL) {
        uint32_t raw = *rcc_rsr;
        bsp_reset_reason_t r = decode_rsr(raw);

        s_captured_reason = r;

        /* RM0468 Rev 3 Section 8.7.46: Set RMVF (bit 16) to clear all latched reset flags */
        *rcc_rsr = raw | BSP_RCC_RSR_RMVF_Msk;

        if (out != NULL) {
            *out = r;
        }
        ok = true;
    }
    return ok;
}

KDI1_PRIV_FUNC uint32_t bsp_reset_reason_latched_raw(void)
{
    return s_captured_reason.raw_rsr;
}

bsp_reset_reason_t bsp_reset_reason_get(void)
{
    uint32_t raw = 0u;
    bsp_reset_reason_t out = decode_rsr(0u);

    if (bsp_svc_read_u32(BSP_SVC_ID_RESET_REASON_GET, 0u, &raw) == BSP_SVC_OK) {
        out = decode_rsr(raw);
    }
    return out;
}

#if defined(PLATFORM_TARGET_STM32H7)
KDI1_PRIV_FUNC bool bsp_reset_reason_init(void)
{
    /* MISRA Rule 11.4 deviation DEV-101: MMIO address from RM0468 Table 61 */
    volatile uint32_t *rcc_rsr = (volatile uint32_t *)BSP_RCC_RSR_ADDR;
    return bsp_reset_reason_capture_regs(rcc_rsr, NULL);
}
#endif
