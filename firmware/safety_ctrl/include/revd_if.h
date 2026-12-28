#ifndef REVD_IF_H
#define REVD_IF_H

#include <stdbool.h>
#include <stdint.h>
#include "safety_ctrl.h"

/*
 * Rev D diagnostic interface (TSR-09, TSR-10) — ADC/EXTI drivers stay behind revd_if.
 *
 * Pin assignments per KDI-1 rev D schematic (hardware lead; not yet verified against schematic;
 * cross-checked against rev C pinmap.md §2: both PD5 and PA6 are NC on rev C, zero conflicts):
 *   - OV_FAULT_MCU: PD5 (EXTI5), active-high, rising-edge; ~2.9 V when tripped via R58/R59,
 *     C51 = 10 nF.
 *   - LV_OUT_SENSE: +LV_IN_INV readback on PA6 (ADC12_INP3); divider R60 = 100 kOhm /
 *     R61 = 5.1 kOhm (exact integer gain ratio 51 / 1051 = 0.048525, reported as 0.04853),
 *     C52 = 100 nF; uses same longest ADC sample time as PA0 (810.5 cycles, architecture.md
 *     v1.0 & DS13313 Table 80 p.164; WP3 register-code macro TBD).
 *
 * Note: safety_ctrl does NOT use revd_if_lv_readback_on() (retired by WP3; always reports
 * invalid). The Rev D LV ratio rule reads V_LV from vbat_telemetry_get() (lv_out_mv,
 * lv_out_valid, sample_seq) as the interim source per KC-20 / DEV-007; safety_ctrl performs
 * no raw ADC scaling. Constants below document the hardware contract for stubs/WP1/WP3.
 *
 * CONTRACT (ED-15): Strictly non-blocking (timeout = 0, no mutexes/busy-waits),
 * O(1) bounded WCET, safe from unprivileged task context.
 */
#if (SAFETY_CTRL_BOARD_REV_D != 0)
/* OV_FAULT_MCU — PD5 / EXTI5 (per KDI-1 rev D schematic; hardware lead, unverified) */
#define REVD_OV_FAULT_GPIO_PIN          (5u)      /* GPIOD pin 5 (PD5) */
#define REVD_OV_FAULT_EXTI_LINE         (5u)      /* EXTI5, rising-edge, active-high */
#define REVD_OV_FAULT_ACTIVE_HIGH       (1u)
#define REVD_OV_FAULT_TRIP_NOM_MV       (2900u)   /* ~2.9 V at MCU via R58/R59, C51 = 10 nF */
#define REVD_OV_FAULT_FILTER_C_NF       (10u)     /* C51 = 10 nF */

/* LV_OUT_SENSE (+LV_IN_INV) — PA6 / ADC12_INP3 (per KDI-1 rev D schematic; hardware lead, unverified) */
#define REVD_LV_SENSE_GPIO_PIN          (6u)      /* GPIOA pin 6 (PA6) */
#define REVD_LV_SENSE_ADC_CHANNEL       (3u)      /* ADC12_INP3 */
#define REVD_LV_SENSE_R_TOP_OHM         (100000u) /* R60 = 100 kOhm */
#define REVD_LV_SENSE_R_BOT_OHM         (5100u)   /* R61 = 5.1 kOhm */
#define REVD_LV_SENSE_GAIN_NUM          (51u)     /* Exact integer gain ratio 51/1051 = 0.048525 */
#define REVD_LV_SENSE_GAIN_DEN          (1051u)
#define REVD_LV_SENSE_FILTER_C_NF       (100u)    /* C52 = 100 nF */
#define REVD_LV_SENSE_SAMPLE_CYCLES_X2  (1621u)   /* 810.5 cycles (same as PA0; DS13313 Table 80 p.164) */
#endif

bool revd_if_available(void);
bool revd_if_lv_readback_on(bool *on, bool *valid);
bool ov_fault_if_active(bool *active);

#endif /* REVD_IF_H */
