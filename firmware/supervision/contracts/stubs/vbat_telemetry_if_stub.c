#include "vbat_telemetry_if.h"
#include "contract_stubs.h"

#include <string.h>

static vbat_telemetry_snapshot_t s_snap;
static uint32_t                  s_safety_state = TELEMETRY_SAFETY_STATE_SAFE_OFF;

static bool stub_lv_is_off(void)
{
    return (s_safety_state == TELEMETRY_SAFETY_STATE_SAFE_OFF) ||
           (s_safety_state == TELEMETRY_SAFETY_STATE_STANDBY_LV_OFF) ||
           (s_safety_state == TELEMETRY_SAFETY_STATE_FAULT_OFF);
}

void vbat_telemetry_stub_reset(void)
{
    (void)memset(&s_snap, 0, sizeof(s_snap));
    s_snap.gain_ppm = VBAT_TEL_GAIN_NOMINAL_PPM;
    s_safety_state = TELEMETRY_SAFETY_STATE_SAFE_OFF;
}

void vbat_telemetry_stub_set_snapshot(const vbat_telemetry_snapshot_t *snap)
{
    if (snap != NULL) {
        s_snap = *snap;
    }
}

void vbat_telemetry_stub_set_safety_state(uint32_t state)
{
    s_safety_state = state;
}

vbat_tel_status_t vbat_telemetry_get(vbat_telemetry_snapshot_t *out_snap)
{
    if (out_snap == NULL) {
        return VBAT_TEL_ERR_PARAM;
    }
    *out_snap = s_snap;
    return VBAT_TEL_OK;
}

vbat_tel_status_t vbat_telemetry_compute_cal(uint32_t reference_mv,
                                             uint32_t *out_gain_ppm)
{
    uint64_t num;
    uint64_t computed;

    if ((out_gain_ppm == NULL) || (reference_mv == 0u)) {
        return VBAT_TEL_ERR_PARAM;
    }
    if (!stub_lv_is_off()) {
        return VBAT_TEL_ERR_LV_NOT_OFF;
    }
    if ((!s_snap.valid) || (s_snap.vbat_median_mv == 0u)) {
        return VBAT_TEL_ERR_NOT_READY;
    }
    num = (uint64_t)reference_mv * (uint64_t)VBAT_TEL_GAIN_NOMINAL_PPM;
    computed = num / (uint64_t)s_snap.vbat_median_mv;
    if ((computed < (uint64_t)VBAT_TEL_GAIN_MIN_PPM) ||
        (computed > (uint64_t)VBAT_TEL_GAIN_MAX_PPM)) {
        return VBAT_TEL_ERR_OUT_OF_RANGE;
    }
    *out_gain_ppm = (uint32_t)computed;
    return VBAT_TEL_OK;
}

vbat_tel_status_t vbat_telemetry_set_cal(uint32_t gain_ppm, bool calibrated)
{
    if (!stub_lv_is_off()) {
        return VBAT_TEL_ERR_LV_NOT_OFF;
    }
    if (!calibrated) {
        s_snap.gain_ppm = VBAT_TEL_GAIN_NOMINAL_PPM;
        s_snap.calibrated = false;
        return VBAT_TEL_OK;
    }
    if ((gain_ppm < VBAT_TEL_GAIN_MIN_PPM) || (gain_ppm > VBAT_TEL_GAIN_MAX_PPM)) {
        return VBAT_TEL_ERR_OUT_OF_RANGE;
    }
    s_snap.gain_ppm = gain_ppm;
    s_snap.calibrated = true;
    return VBAT_TEL_OK;
}
