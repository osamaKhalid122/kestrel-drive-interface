#ifndef KDI1_VBAT_H
#define KDI1_VBAT_H

#include <stdbool.h>
#include <stdint.h>

#include "bsp_config.h"
#include "bsp_config_block.h"

/*
 * KDI-1 WP3 VBAT measurement: WP3-owned public API (Phase A).
 *
 * Implemented frozen interfaces (not declared here):
 *   - vbat_if.h            safety path: unsmoothed median-of-3, NO EMA (AC-05)
 *   - vbat_telemetry_if.h  telemetry EMA path + one-point calibration
 *   - revd_if.h            rev D readback / OV_FAULT / revd_available (REV_D=1)
 *
 * Board revision selector: WP3 uses KDI1_BOARD_REV_D (bsp_config.h). The frozen
 * revd_if.h gates its constants on SAFETY_CTRL_BOARD_REV_D, so WP3 maps one to
 * the other and rejects a mismatch.
 */
#ifndef SAFETY_CTRL_BOARD_REV_D
#define SAFETY_CTRL_BOARD_REV_D KDI1_BOARD_REV_D
#endif
#if (SAFETY_CTRL_BOARD_REV_D != KDI1_BOARD_REV_D)
#error "SAFETY_CTRL_BOARD_REV_D and KDI1_BOARD_REV_D disagree"
#endif

/*
 * ADC sample-time field code. This is the "WP3 register-code macro TBD" named in
 * the frozen revd_if.h (REVD_LV_SENSE_SAMPLE_CYCLES_X2 = 1621, i.e. 810.5 cycles).
 *   SMP[2:0] = 111b = 7: 810.5 ADC clock cycles
 *   RM0468 Rev 3 section 28.6.6 (ADC_SMPR1) and 28.6.7 (ADC_SMPR2)
 *   DS13313 Rev 5 Table 80 (p.164): tS max 810.5 1/fADC
 */
#define VBAT_ADC_SMP_810_5_CODE      (7u)

/* Sampling cadence: TIM6 trigger at 50 Hz, 20 ms period (architecture section 9, derivation). */
#define VBAT_SAMPLE_PERIOD_MS        (20u)

/* Stale limit shared with WP2: SAFETY_VBAT_STALE_MS = 60 ms (safety_ctrl.h). Age > 60 ms is stale. */
#define VBAT_STALE_LIMIT_MS          (60u)

/* Divider: R45 100k / R46 5.1k, ratio 5.1/105.1 (pinmap.md section 3.3). VBAT = Vpin * 1051 / 51. */
#define VBAT_DIVIDER_NUM             (1051u)
#define VBAT_DIVIDER_DEN             (51u)

/* 12-bit full scale = 2^12 - 1 (RM0468 Rev 3 section 28.4.34: FULL_SCALE = 2^N - 1). */
#define VBAT_ADC_FULL_SCALE_12B      (4095u)

/* VREFINT calibration conditions: VDDA = 3.3 V (DS13313 Rev 5 Table 18, p.96). */
#define VBAT_VREFINT_CAL_VDDA_MV     (3300u)

/* Runtime cut limits mirrored from WP2 (safety_ctrl.h SAFETY_VBAT_CUT_MIN/MAX_MV). */
#define VBAT_AWD_LOW_LIMIT_MV        (11000u)
#define VBAT_AWD_HIGH_LIMIT_MV       (44000u)

/*
 * Rev D LV_OUT_SENSE: WP3 applies no LV on/off threshold or decision (Lead ruling ask-exd4nw).
 * The ratio rule lives in WP2 safety_ctrl. WP3 publishes the scaled LV_OUT mV in
 * vbat_telemetry_snapshot_t.lv_out_mv / lv_out_valid next to vbat_median_mv and sample_seq.
 * Nets VERIFIED (schematic): Hardware Lead netlist, rev D PR #1 HEAD 64929a6, sheet 1
 * "Power Input & Automotive Protection": PA6 = U4 pin 30 (ADC12_INP3), R60 100k / R61 5.1k.
 */

/** @brief One completed 50 Hz scan, produced by drv_adc (or injected by host tests). */
typedef struct {
    uint16_t pa0_raw;        /**< ADC1_INP16 (PA0) VBAT divider, 12-bit. */
    uint16_t vrefint_raw;    /**< VREFINT conversion, 12-bit (ADC2 VINP[17], see design note). */
    uint16_t vrefint_cal;    /**< Factory VREFINT_CAL (DS13313 Rev 5 Table 18: 0x1FF1E860). */
#if (KDI1_BOARD_REV_D != 0)
    uint16_t pa6_raw;        /**< ADC12_INP3 (PA6) LV_OUT_SENSE, 12-bit. */
    bool     pa6_read_ok;    /**< False on PA6 ADC conversion/read failure. */
    bool     pd5_read_ok;    /**< False on PD5 OV_FAULT_MCU GPIO read failure. */
    bool     pd5_active;     /**< PD5 level, active-high (revd_if.h REVD_OV_FAULT_ACTIVE_HIGH). */
#endif
    bool     adc_ok;         /**< False on ADC1 conversion error / overrun for this scan. */
    uint32_t now_ms;         /**< Time of this scan (osal_tick_ms domain). */
} vbat_scan_t;

/**
 * @brief Initialise WP3 state and load the calibration from the CRC-protected config block.
 * @param cfg Pointer to the config block, or NULL for an uncalibrated unit.
 * @return true when a valid calibration was loaded; false when nominal gain is used.
 * @context Init, before the scheduler starts.
 */
bool vbat_init(const bsp_flash_cfg_block_t *cfg);

/**
 * @brief Process one completed scan: scale, median-of-3, EMA, publish snapshots.
 * @return true if the scan produced a new valid safety sample.
 * @context Single writer only (ADC end-of-sequence context or the owning task). Never concurrent writers.
 */
bool vbat_on_scan(const vbat_scan_t *scan);

/**
 * @brief AWD1 event: increments the sticky awd_event_count (saturates at UINT32_MAX).
 * Lead ruling: no runtime-registered callbacks on the ASIL D path. The count is published in the
 * seqlocked telemetry snapshot (awd_event_count); a non-zero value is the sticky fast-fault indication.
 * Never writes PD3. ISR context allowed.
 */
void vbat_on_awd_event(void);

/**
 * @brief Convert a VBAT limit (mV) to the left-aligned AWD1 threshold register value for a VDDA.
 * @param vbat_limit_mv VBAT threshold in mV.
 * @param vdda_mv       VDDA estimate in mV (non-zero).
 * @param out_reg       Receives 12-bit code << 4 (RM0468 Rev 3 Table 233: 12-bit, LTR1/HTR1[3:0] = 0000).
 * @return true on success; false on NULL, zero VDDA or code > 4095.
 */
bool vbat_awd_threshold_reg(uint32_t vbat_limit_mv, uint32_t vdda_mv, uint32_t *out_reg);

/** @brief CRC-32/ISO-HDLC (IEEE 802.3) as used by the config block: init 0xFFFFFFFF, reflected 0xEDB88320, final XOR. */
uint32_t vbat_crc32(const uint8_t *data, uint32_t len);

#endif /* KDI1_VBAT_H */
