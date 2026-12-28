#ifndef KDI1_EXT_WDG_IF_H
#define KDI1_EXT_WDG_IF_H

#include <stdbool.h>
#include "bsp_config.h"

/*
 * KDI-1 External Window Watchdog Stub Interface (Architecture v1.3 Decision D1)
 *
 * Gated strictly by KDI1_BOARD_REV_E (compiled out for rev C and rev D, which
 * are QM boards with claim "ASIL D architecture, not achieved").
 * Part choice (TPS3850-Q1 / TPS3431-Q1), timing, and WDI pin are UNVERIFIED
 * rev E candidates (architecture v1.3 Section 22.2 & Section 23 D1).
 */

#if (KDI1_BOARD_REV_E != 0)
bool ext_wdg_if_init(void);
void ext_wdg_if_kick(void);
bool ext_wdg_if_fault_active(void);
#endif

#endif /* KDI1_EXT_WDG_IF_H */
