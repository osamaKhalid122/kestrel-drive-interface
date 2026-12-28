#include <stddef.h>
#include "vbat_internal.h"

/*
 * VDDA from factory VREFINT calibration.
 * RM0468 Rev 3 section 28.4.34: VREF+ = 3.3 V x VREFINT_CAL / VREFINT_DATA.
 * DS13313 Rev 5 Table 18 (p.96): VREFINT_CAL acquired at VDDA = 3.3 V, address 0x1FF1E860.
 */
bool vbat_scale_vdda_mv(uint16_t vrefint_cal, uint16_t vrefint_raw, uint32_t *vdda_mv)
{
    bool ok = false;

    if (vdda_mv != NULL) {
        *vdda_mv = 0u;
        if ((vrefint_raw == 0u) || (vrefint_cal == 0u) ||
            (vrefint_raw > VBAT_ADC_FULL_SCALE_12B) || (vrefint_cal > VBAT_ADC_FULL_SCALE_12B)) {
            /* WP3-06: zero or out-of-range 12-bit inputs are invalid. */
        } else {
            const uint64_t num = (uint64_t)VBAT_VREFINT_CAL_VDDA_MV * (uint64_t)vrefint_cal;
            const uint64_t den = (uint64_t)vrefint_raw;
            *vdda_mv = (uint32_t)((num + (den / 2u)) / den);
            ok = true;
        }
    }
    return ok;
}

/*
 * Rail voltage (VBAT on PA0, LV_OUT_SENSE on PA6) from a divider pin conversion.
 * RM0468 Rev 3 section 28.4.34:
 *   VCHANNELx = 3.3 V x VREFINT_CAL x ADC_DATA / (VREFINT_DATA x FULL_SCALE)
 *   FULL_SCALE = 2^N - 1 = 4095 at 12 bits.
 * Divider inverse 1051/51 (pinmap.md section 3.3; revd_if.h REVD_LV_SENSE_GAIN_NUM/DEN).
 * One-point calibration: multiply by gain_ppm / 1000000 (architecture section 9, D11).
 *
 *   rail_mv = 3300 * cal * raw * 1051 * gain_ppm / (vref_raw * 4095 * 51 * 1000000)
 *
 * Overflow bounds (uint64_t max 1.845e19):
 *   n1 = 3300 * 1000 * cal * raw <= 3.3e6 * 65535 * 65535 = 1.417e16
 *   rail_uv = pin_uv * 1051 <= 1.417e16 * 1051 = 1.490e19 (vref_raw = 1 worst case)
 *   rail_uv * gain_ppm: gain_ppm is limited by callers to <= VBAT_TEL_GAIN_MAX_PPM
 *   (1050000); 1.490e19 * 1050000 overflows, so stage 3 checks before multiplying.
 * Intermediate divisions truncate by < 1 uV, far below 1 mV resolution.
 */
bool vbat_scale_pin_to_rail_mv(uint16_t raw, uint16_t vrefint_cal, uint16_t vrefint_raw,
                               uint32_t gain_ppm, uint32_t *out_mv)
{
    bool ok = false;

    if (out_mv != NULL) {
        *out_mv = 0u;
        /* WP3-06: reject vrefint_cal == 0 and raw values above the 12-bit full scale. */
        if ((vrefint_raw != 0u) && (vrefint_cal != 0u) && (gain_ppm != 0u) &&
            (raw <= VBAT_ADC_FULL_SCALE_12B) && (vrefint_raw <= VBAT_ADC_FULL_SCALE_12B) &&
            (vrefint_cal <= VBAT_ADC_FULL_SCALE_12B)) {
            const uint64_t n1 = (uint64_t)VBAT_VREFINT_CAL_VDDA_MV * 1000u *
                                (uint64_t)vrefint_cal * (uint64_t)raw;
            const uint64_t d1 = (uint64_t)vrefint_raw * (uint64_t)VBAT_ADC_FULL_SCALE_12B;
            const uint64_t pin_uv = n1 / d1;
            const uint64_t rail_uv = (pin_uv * (uint64_t)VBAT_DIVIDER_NUM) / (uint64_t)VBAT_DIVIDER_DEN;
            const uint64_t den3 = 1000000ULL * 1000ULL;

            if (rail_uv <= (UINT64_MAX / (uint64_t)gain_ppm)) {
                const uint64_t scaled = rail_uv * (uint64_t)gain_ppm;
                uint64_t mv = 0u;
                /* CERT INT30-C: guard the rounding addition (WP3-06). */
                if (scaled <= (UINT64_MAX - (den3 / 2u))) {
                    mv = (scaled + (den3 / 2u)) / den3;
                } else {
                    mv = (uint64_t)UINT32_MAX + 1u;
                }
                if (mv <= (uint64_t)UINT32_MAX) {
                    *out_mv = (uint32_t)mv;
                    ok = true;
                }
            }
        }
    }
    return ok;
}
