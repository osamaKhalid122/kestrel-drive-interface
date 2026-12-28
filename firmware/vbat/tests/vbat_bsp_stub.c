/* Host-only TU: own RELEASE guard for every host-test define (Lead ruling, WP4-14 rule). */
#if defined(KDI1_TEST_HOOKS) && defined(BUILD_PROFILE_RELEASE)
#error "KDI1_TEST_HOOKS must not be defined in RELEASE builds"
#endif
#if defined(VBAT_TEST_HOOKS) && defined(BUILD_PROFILE_RELEASE)
#error "VBAT_TEST_HOOKS must not be defined in RELEASE builds"
#endif
#include "vbat_bsp_if.h"
#include "fake_adc_hw.h"
#include "drv_adc.h"

/* Host stub of the WP1 BSP hooks. */
static bool s_ready = true;

void vbat_bsp_stub_set_ready(bool ready);
void vbat_bsp_stub_set_ready(bool ready) { s_ready = ready; }

bool vbat_bsp_prestart_check(void)
{
    return s_ready;
}

bool vbat_bsp_pd5_read(bool *active)
{
    bool ok = false;
    if (active != NULL) {
        *active = ((fake_adc_get(DRV_GPIOD_BASE + DRV_GPIO_IDR_OFFS) & (1uL << DRV_PIN_PD5)) != 0u);
        ok = true;
    }
    return ok;
}
