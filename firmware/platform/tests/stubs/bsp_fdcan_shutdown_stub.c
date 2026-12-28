#if (defined(KDI1_TEST_HOOKS) || defined(KDI1_PLATFORM_TEST_HOOKS) || defined(PLATFORM_IWDG_DEBUG_FREEZE)) && defined(BUILD_PROFILE_RELEASE)
#error "WP1-P2-06/WP4-14: Test/stub TU must not compile with BUILD_PROFILE_RELEASE + test hooks"
#endif
/*
 * KDI-1 WP1 -> WP4 Host Test Stub for bsp_fdcan_shutdown() (Lead ask-ufvzbz)
 *
 * WP4 can mirror this file in can_inv/src/stubs/ for host unit tests of the
 * FDCAN INIT timeout fail-safe path.
 * On target Cortex-M7, WP1 platform/src/bsp_svc.c supplies the privileged SVC
 * (BSP_SVC_ID_FDCAN_SHUTDOWN = 0x19u) that clears NVIC ICER for FDCAN1_IT0 (IRQ 19),
 * FDCAN1_IT1 (IRQ 21), FDCAN_CAL (IRQ 63) and then clears RCC_APB1HENR.FDCANEN (bit 8).
 */
#include "bsp_svc.h"

static uint32_t s_fdcan_shutdown_calls = 0u;
static bool     s_fdcan_nvic_enabled   = true;
static bool     s_fdcan_clk_enabled    = true;

void     bsp_fdcan_shutdown_stub_reset(void);
uint32_t bsp_fdcan_shutdown_stub_calls(void);
bool     bsp_fdcan_shutdown_stub_nvic_enabled(void);
bool     bsp_fdcan_shutdown_stub_clk_enabled(void);

void bsp_fdcan_shutdown_stub_reset(void)
{
    s_fdcan_shutdown_calls = 0u;
    s_fdcan_nvic_enabled   = true;
    s_fdcan_clk_enabled    = true;
}

uint32_t bsp_fdcan_shutdown_stub_calls(void)
{
    return s_fdcan_shutdown_calls;
}

bool bsp_fdcan_shutdown_stub_nvic_enabled(void)
{
    return s_fdcan_nvic_enabled;
}

bool bsp_fdcan_shutdown_stub_clk_enabled(void)
{
    return s_fdcan_clk_enabled;
}

void bsp_fdcan_shutdown(void)
{
    s_fdcan_shutdown_calls++;
    s_fdcan_nvic_enabled = false;
    s_fdcan_clk_enabled  = false;
}
