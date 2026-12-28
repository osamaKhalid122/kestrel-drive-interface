#ifndef VBAT_IF_H
#define VBAT_IF_H

#include <stdbool.h>
#include <stdint.h>

/*
 * VBAT interface (WP3 -> WP2 safety_ctrl).
 *
 * AC-05 / Lead ruling:
 *   - WP3 delivers the UNSMOOTHED median-of-3 value to safety_ctrl (NO EMA).
 *     The EMA filter is for telemetry/display only.
 * AC-01 / WP2-ED-29:
 *   - *sample_seq starts at 1u on the first valid sample after boot (0u is
 *     reserved for safety_ctrl's init state) and increments by 1 on each new
 *     median-of-3 sample (~20 ms cadence).
 *   - safety_ctrl debounces on 3 consecutive NEW out-of-range samples and
 *     latches SAFETY_FAULT_VBAT_INVALID if no new sample arrives for > 60 ms.
 * WP2-ED-15:
 *   - Returns true on valid I/O read, false on driver/channel error.
 *   - Non-blocking, deterministic bounded execution, zero dynamic allocation.
 */
bool vbat_if_get_mv(uint32_t *mv, uint32_t *sample_seq, bool *valid);

#endif /* VBAT_IF_H */
