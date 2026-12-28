#include "ext_wdg_if.h"
#include <stdint.h>

#if (KDI1_BOARD_REV_E != 0)
static bool s_ext_wdg_init = false;
static uint32_t s_ext_wdg_kicks = 0u;

bool ext_wdg_if_init(void)
{
    s_ext_wdg_init = true;
    s_ext_wdg_kicks = 0u;
    return true;
}

void ext_wdg_if_kick(void)
{
    if (s_ext_wdg_init) {
        s_ext_wdg_kicks++;
    }
}

bool ext_wdg_if_fault_active(void)
{
    return !s_ext_wdg_init;
}
#else
typedef uint8_t kdi1_ext_wdg_rev_e_disabled_t;
#endif
