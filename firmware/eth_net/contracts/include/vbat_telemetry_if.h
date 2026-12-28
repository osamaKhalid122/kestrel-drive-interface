#ifndef KDI1_VBAT_TELEMETRY_IF_H
#define KDI1_VBAT_TELEMETRY_IF_H

/**
 * @file vbat_telemetry_if.h
 * @brief Frozen VBAT telemetry and calibration contract v1.1 (WP3).
 *
 * Ownership:
 *   - Implemented by: WP3 VBAT (ADC/filtering/calibration service).
 *   - Consumed by: WP6 Service Port, WP7 Supervision, telemetry aggregator.
 *   - Note: The safety-critical VBAT path (unsmoothed median-of-3, NO EMA)
 *     is frozen in WP2's vbat_if.h and is also implemented by WP3 without
 *     modification (architecture v1.5 section 9, 21).
 *   - Freeze rule: changes require Firmware Lead approval.
 *
 * Architecture citations:
 *   - Architecture v1.5 section 9 & D11: PA0 ADC1_INP16, R45 100k / R46 5.1k
 *     (nominal 20.6078 ratio), ~50 Hz TIM6 trigger, 12-bit, 810.5 cycles sample
 *     time, VREFINT compensation, median-of-3 for safety, EMA for telemetry only,
 *     one-point calibration stored in CRC-protected flash config block.
 *   - Architecture v1.5 section 9 & 12: Rev D adds PA6 LV_OUT_SENSE (ADC12_INP3,
 *     R60 100k / R61 5.1k) sampled in the same scan.
 *   - Safety guard (KC-02 / CD-15): BOTH vbat_telemetry_compute_cal() and
 *     vbat_telemetry_set_cal() MUST independently query safety_ctrl_get_state()
 *     inside WP3 and return VBAT_TEL_ERR_LV_NOT_OFF unless the state is
 *     SAFETY_STATE_SAFE_OFF, SAFETY_STATE_STANDBY_LV_OFF, or SAFETY_STATE_FAULT_OFF.
 *     WP3 MUST NOT trust caller-supplied LV-off flags.
 */

#include <stdbool.h>
#include <stdint.h>

/** @brief Nominal gain in parts per million (1.000000x nominal 20.6078 ratio). */
#define VBAT_TEL_GAIN_NOMINAL_PPM       (1000000u)

/** @brief Acceptable one-point calibration gain bounds (+/- 5%, CD-03, KC-05). */
#define VBAT_TEL_GAIN_MIN_PPM           (950000u)
#define VBAT_TEL_GAIN_MAX_PPM           (1050000u)

/** @brief Status codes for VBAT telemetry and calibration operations. */
typedef enum {
    VBAT_TEL_OK = 0u,
    VBAT_TEL_ERR_PARAM = 1u,
    VBAT_TEL_ERR_NOT_READY = 2u,
    VBAT_TEL_ERR_OUT_OF_RANGE = 3u,
    VBAT_TEL_ERR_LV_NOT_OFF = 4u,
    VBAT_TEL_ERR_STORAGE = 5u
} vbat_tel_status_t;

/**
 * @brief Non-blocking telemetry snapshot from WP3 (double-buffered / seqlock).
 *
 * Ordered widest-to-narrowest to eliminate internal padding.
 */
typedef struct {
    uint32_t vbat_median_mv;      /**< Unsmoothed median-of-3 VBAT (mV), same value as vbat_if. */
    uint32_t vbat_ema_mv;         /**< EMA-smoothed VBAT (mV), telemetry/display only (sec 9). */
    uint32_t vdda_mv;             /**< VREFINT-derived VDDA estimate (mV). */
    uint32_t lv_out_mv;           /**< Rev D PA6 LV_OUT_SENSE (mV); 0 when REV_D=0. */
    uint32_t gain_ppm;            /**< Active calibration gain in ppm (nominal 1000000). */
    uint32_t sample_seq;          /**< Monotonic 50 Hz sample sequence (starts at 1). */
    uint32_t awd_event_count;     /**< Count of ADC1 analog watchdog trips since boot (sec 9). */
    bool     valid;               /**< True once valid samples are available and fresh. */
    bool     calibrated;          /**< True if valid one-point calibration is loaded (sec 9/D11). */
    bool     lv_out_valid;        /**< True on rev D when PA6 readback sample is valid. */
} vbat_telemetry_snapshot_t;

/**
 * @brief Read latest VBAT telemetry snapshot without blocking.
 * @param out_snap Destination snapshot pointer (non-null).
 * @return VBAT_TEL_OK on success, VBAT_TEL_ERR_PARAM if out_snap is NULL.
 * @context Any unprivileged task context. Non-blocking, O(1), no mutex.
 */
vbat_tel_status_t vbat_telemetry_get(vbat_telemetry_snapshot_t *out_snap);

/**
 * @brief Compute a one-point VBAT gain correction (architecture v1.5 sec 9, D11, CD-03).
 *
 * Computes gain_ppm from meter-measured reference_mv against the current
 * uncalibrated VBAT reading.
 *
 * SAFETY GUARD (KC-02 / CD-15): WP3 MUST query safety_ctrl_get_state() itself and
 * return VBAT_TEL_ERR_LV_NOT_OFF unless the state is SAFETY_STATE_SAFE_OFF,
 * SAFETY_STATE_STANDBY_LV_OFF, or SAFETY_STATE_FAULT_OFF.
 *
 * @param reference_mv  Known battery voltage measured with a calibrated meter (mV).
 * @param out_gain_ppm  Receives computed gain in ppm (1000000 = 1.0x) within
 *                      [950000, 1050000] (+/- 5%) for storage into WP1's
 *                      CRC-protected bsp_flash_cfg_block_t.
 * @return VBAT_TEL_OK on success, VBAT_TEL_ERR_LV_NOT_OFF if LV is not off,
 *         VBAT_TEL_ERR_NOT_READY if sample invalid, or VBAT_TEL_ERR_OUT_OF_RANGE.
 * @context service task (prio 2) only. Never from ISR.
 */
vbat_tel_status_t vbat_telemetry_compute_cal(uint32_t reference_mv,
                                             uint32_t *out_gain_ppm);

/**
 * @brief Apply a validated calibration gain (loaded from WP1 flash config block).
 *
 * SAFETY GUARD (KC-02 / CD-15): WP3 MUST query safety_ctrl_get_state() itself and
 * return VBAT_TEL_ERR_LV_NOT_OFF unless the state is SAFETY_STATE_SAFE_OFF,
 * SAFETY_STATE_STANDBY_LV_OFF, or SAFETY_STATE_FAULT_OFF. Pre-scheduler boot init
 * satisfies this because safety_ctrl starts in SAFETY_STATE_SAFE_OFF.
 *
 * @param gain_ppm    Gain in ppm (must be within [950000, 1050000] when calibrated is true).
 * @param calibrated  True if backed by a valid CRC-checked config block; false reverts to nominal.
 * @return VBAT_TEL_OK on success, VBAT_TEL_ERR_LV_NOT_OFF if LV is not off,
 *         or VBAT_TEL_ERR_OUT_OF_RANGE.
 * @context Pre-scheduler init or service task (prio 2) only. Never from ISR.
 */
vbat_tel_status_t vbat_telemetry_set_cal(uint32_t gain_ppm, bool calibrated);

#endif /* KDI1_VBAT_TELEMETRY_IF_H */
