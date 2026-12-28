# KDI-1 WP3 VBAT measurement: design note (Rev 1, Phase A)

Status: Phase A (design, public API, skeleton gate). Architecture reference: architecture.md (v1.5 on disk; brief cites v1.3) sections 4, 5, 9, 12, 19, 21, 23 D11; pinmap.md section 3.3.

## 1. Scope and ownership
WP3 owns ADC sampling, VREFINT compensation, scaling, the safety median-of-3, the telemetry EMA, one-point calibration, AWD1 threshold computation and event counting, and (REV_D=1) the PA6 LV_OUT_SENSE readback, the PD5 OV_FAULT_MCU read status and the revd_available signal (brief item 7, Lead ruling FR-19).

Implemented frozen interfaces:
- vbat_if.h (WP2): bool vbat_if_get_mv(uint32_t *mv, uint32_t *sample_seq, bool *valid). mv is the unsmoothed median-of-3, no EMA. sample_seq starts at 1 on the first valid median and increments once per new 50 Hz sample; rollover from UINT32_MAX goes to 1, never 0.
- vbat_telemetry_if.h (contract): vbat_telemetry_get, vbat_telemetry_compute_cal, vbat_telemetry_set_cal.
- revd_if.h (WP2): revd_if_available, revd_if_lv_readback_on, ov_fault_if_active.

WP3 public header include/vbat.h: vbat_init, vbat_on_scan, vbat_on_awd_event, vbat_awd_threshold_reg, vbat_crc32, and VBAT_ADC_SMP_810_5_CODE.
include/drv_adc.h: cited register constants and drv_adc_build_config (configuration image, no register access yet).

## 2. Sample-time macro for revd_if.h "WP3 register-code macro TBD"
VBAT_ADC_SMP_810_5_CODE = 7 (SMP[2:0] = 111b: 810.5 ADC clock cycles). RM0468 Rev 3 sections 28.6.6 and 28.6.7; DS13313 Rev 5 Table 80 p.164.

## 3. ADC / TIM6 configuration (Phase A: image only)
- PA0 = ADC1_INP16, PA6 = ADC12_INP3 (DS13313 Rev 5 Table 7).
- VREFINT is on ADC2 VINP[17] (RM0468 Rev 3 Table 223), selected by SYSCFG_ADC2ALT bit 1 ADC2_ROUT1 (section 12.4.11). RM0468 section 28.4.34 also names VREFEN in ADC3_CCR (bit 22, section 29.7.1). So VREFINT cannot be part of the ADC1 scan as brief item 1 words it. Design: ADC2 converts VREFINT on the same TIM6 trigger. Raised to the Lead.
- 12-bit: ADC_CFGR RES[2:0] = 110 (section 28.6.4).
- Trigger: EXTSEL = 01101 tim6_trgo (Table 226), EXTEN = 01 rising (section 28.6.4).
- TIM6 kernel clock 200 MHz: WP1 sets HPRE /2 (hclk 200 MHz) and APB1 /2; RM0468 Table 53 with TIMPRE = 0 and D2PPRE1 = 100 gives timer clock = hclk1. PSC = 1999, ARR = 1999 gives 50 Hz. MMS = 010 update as TRGO (TIM6 CR2).
- AWD1 on single regular channel PA0 (AWD1EN, AWD1SGL, AWD1CH = 16). 12-bit thresholds are left aligned, low 4 bits 0 (Table 233).

## 4. Scaling
VDDA = 3300 mV x VREFINT_CAL / VREFINT_DATA (RM0468 section 28.4.34; DS13313 Table 18 p.96, cal address 0x1FF1E860).
rail_mv = 3300 x cal x raw x 1051 x gain_ppm / (vref x 4095 x 51 x 1000000), integer, rounded at the end; FULL_SCALE = 2^N - 1 = 4095. Divide-by-zero (vref 0, gain 0) and uint64 overflow guarded.

## 5. Filters and snapshots
- Safety: sliding median-of-3 over the last three scaled samples; published only once three valid samples exist. Failed scan: io_ok = false, valid = false.
- Telemetry: EMA with weight 1/4 on the raw scaled sample, telemetry only.
- Both snapshots use a single-writer seqlock (odd while writing). No osal_critical_enter/exit (KC-01). No OSAL_WAIT_FOREVER (KC-04). Readers retry at most 4 times, then report not ready.
- Telemetry valid goes false when the last scan is older than 60 ms.

## 6. Calibration
- Load from bsp_flash_cfg_block_t: magic, version, CRC-32 (IEEE 802.3, same algorithm as WP2 safety_crc32) over bytes 0x00..0x3B, flag BSP_CFG_FLAG_VBAT_CAL_VALID, gain within [950000, 1050000]. Otherwise nominal 1000000 and calibrated = false.
- compute_cal and set_cal check safety_ctrl_get_state() and are allowed only in SAFE_OFF, STANDBY_LV_OFF, FAULT_OFF; otherwise VBAT_TEL_ERR_LV_NOT_OFF (KC-02, contracts v1.1 decision). compute_cal undoes the active gain so the result is relative to nominal.
- Contracts: copies are from the lead pack now on disk (README v1.2, which carries the v1.1 KC-01..KC-10 closures). compute_cal(reference_mv, out_gain_ppm) has no lv_is_off parameter; WP3 relies only on its own safety_ctrl_get_state() check (CD-15). sha256s are in contracts/CONTRACTS_VERSION.

## 6a. Contract issues (closed against the current pack)
| ID | Issue in v1.0 | Resolution |
|---|---|---|
| KC-01 | osal_critical_enter/exit unusable from unprivileged tasks | Removed from osal.h. WP3 uses a single-writer seqlock; no osal_critical call. |
| KC-02 | set_cal could change the live safety gain while LV is on | set_cal and compute_cal check safety_ctrl_get_state(); allowed only in SAFE_OFF, STANDBY_LV_OFF, FAULT_OFF, else VBAT_TEL_ERR_LV_NOT_OFF. Tested for each allowed state, LV_ENABLING, LV_ON, SHUTDOWN and an out-of-enum value. |
| KC-04 | OSAL_WAIT_FOREVER | Not used anywhere in WP3. |
| KC-05 | v1.0 comment said +/-10% while macros are +/-5% | Comment now says +/-5%; WP3 enforces [950000, 1050000]. |

WP3 has no task of its own and makes no supervision check-in; the task that calls WP3 owns check-in.

## 7. revd_available (REV_D=1)
False at init. True once PA6 and PD5 have each produced a valid sample, both last reads succeeded, and PA6 age <= 60 ms. False on PA6 or PD5 read failure, ADC failure, or PA6 age > 60 ms (60 stays true, 61 false). Age uses unsigned subtraction, so tick wrap is safe. It recovers when both paths read valid again; WP2 owns latching FAULT_OFF.

## 8. UNVERIFIED
| Item | Status |
|---|---|
| LV_OUT_SENSE boolean threshold (VBAT/2) | UNVERIFIED, no source defines it |
| EMA weight 1/4 | UNVERIFIED, not fixed by architecture |
| Rev D pins PA6/PD5 against schematic | UNVERIFIED |
| VREFEN enable path via ADC3_CCR on this device | UNVERIFIED |
| Seqlock ordering on Cortex-M7 (DMB) | UNVERIFIED until Phase B |
| ADC register writes, calibration, hardware behaviour | Not implemented in Phase A |
| VBAT accuracy after calibration | UNVERIFIED (architecture 22.2) |

# Phase B addendum

## B1. VREFINT connection and VREFEN (RM0468 Rev 3, cross-checked against the ST HAL/CMSIS headers)
- RM0468 Rev 3 Table 223 "ADC interconnection" (ADC1/ADC2), p.979: "ADC2 VINP[17](1) | VREFINT"; footnote (1): "ADC2 VINP[17] alternate connection can be switched though SYSCFG_ADC2ALT register."
- RM0468 Rev 3 Table 242 (ADC3), p.1104: "ADC3 VINP[18] | VREFINT".
- RM0468 Rev 3 section 28.4.34, Figure 228 note, p.1054: "The VREFEN bit of the ADC3_CCR register as well as the SYSCFG_ADC2ALT control register must be configured to enable the conversion of the corresponding ADC internal channel (VREFINT)."
- RM0468 Rev 3 section 28.4.11 note: "To convert one of the internal analog channels, enable the corresponding analog sources by programming VREFEN and VBATEN bits in the ADC3_CCR registers, and select the multiplexer by SYSCFG_ADC2ALT register."
- RM0468 Rev 3 section 12.4.10 SYSCFG_ADC2ALT, offset 0x30, p.537, bit 1 ADC2_ROUT1: "0: dac1_out2 connected to ADC2 VINP[17] (default); 1: Internal reference voltage (VREFINT) connected to ADC2 VINP[17]".
- RM0468 Rev 3 section 28.7.2 ADCx_CCR (x = 1/2), p.1092: bits 24, 23 and 22 are "Reserved, must be kept at reset value". The ADC12 common CCR has no VREFEN.
- RM0468 Rev 3 section 29.7.1 ADC_CCR (ADC3), offset 0x308: "Bit 22 VREFEN: VREFINT enable".
- HAL cross-check: stm32h7xx_hal_adc.h:722 `ADC_CHANNEL_VREFINT (LL_ADC_CHANNEL_VREFINT)` with comment "channel specific to ADC3"; stm32h7xx_ll_adc.h:952 (under ADC3 and ADC_VER_V5_V90, both defined for STM32H723 in stm32h723xx.h:2725) `LL_ADC_CHANNEL_VREFINT (LL_ADC_CHANNEL_18 | ADC_CHANNEL_ID_INTERNAL_CH)`, "available only on ADC instance: ADC3"; stm32h7xx_hal_adc_ex.h:908 `ADC_VREFINT_INSTANCE` = ADC3. CMSIS stm32h723xx.h:19127 documents `SYSCFG_ADC2ALT_ADC2_ROUT1` as "Internal reference voltage (V_REFINT) connected to ADC2 V_INP[17]".
- Assessment: the RM lists VREFINT on ADC2 VINP[17] through SYSCFG_ADC2ALT and on ADC3 VINP[18]; the HAL channel macro names only the ADC3 path. This is reported as a possible disagreement under Lead ruling 1 and is left for the Lead to decide. Lead ruling (superseding ask-4ehfrq ruling 1): VREFINT on ADC2 VINP[17] via SYSCFG_ADC2ALT is FINAL, not provisional. The primary manual wins over the HAL macro. Citations: RM0468 Rev 3 Table 223 p.979; VREFEN in ADC3_CCR, section 28.4.34 note p.1054. Note: HAL ADC_CHANNEL_VREFINT (stm32h7xx_hal_adc.h:722) names ADC3 channel 18 only; this mismatch is recorded and does not change the ADC2 decision. WP1 BSP init sets SYSCFG_ADC2ALT and ADC3_CCR.VREFEN before the scheduler (AC-W3-02); WP3 does not write them.

## B2. Driver
- Thin hardware layer include/drv_adc_hw.h (read32, write32, delay_us). Target implementation src/drv_adc_hw_target.c (DEV-305); host fake tests/fake_adc_hw.c.
- No DMA (Lead ruling 3). ADC1 EOS interrupt reads ADC_DR (twice on REV_D: PA0 then PA6), reads PD5 IDR on REV_D, reads ADC2 DR for VREFINT when ADC2 EOS is set, otherwise marks the scan invalid. Overrun marks the scan invalid.
- AWD hook removed (Lead ruling 2). The AWD1 interrupt calls vbat_on_awd_event, which increments the sticky awd_event_count in the seqlocked telemetry snapshot; later in-range scans do not clear it. safety_ctrl's 1 ms poll can observe it. KC-17 is recorded below in case a dedicated read-only getter is wanted in v1.3.
- Startup waits: regulator startup max 10 us (DS13313 Rev 5 Table 80 p.164), VREFINT startup max 4.4 us (DS13313 Rev 5 Table 17 p.95). The delay loop timing itself is UNVERIFIED (no cycle measurement).
- Calibration and ADRDY polls are bounded by DRV_ADC_POLL_LIMIT; a timeout makes drv_adc_init return false and TIM6 is not started.
- AWD thresholds are computed for nominal VDDA 3300 mV; tracking VDDA is UNVERIFIED.

## B3. Seqlock barriers
Explicit DMB on writer and reader sides on the target: `__asm__ volatile ("dmb" ::: "memory")`. DMB: PM0253 Rev 6 section 3.12.3 p.177; CMSIS `__DMB()`: PM0253 Rev 6 "CMSIS functions" p.61; Cortex-M7 memory ordering: PM0253 Rev 6 section 2.3.4 p.33. Host builds use a compiler barrier. DEV-301.

## B4. Median step response for the runtime cuts
test_cut_step_latency: from 24 V (raw 1445), a step to 10.0 V (raw 602) or to 48.0 V (raw 2890) moves the median-of-3 across the 11.0 V or 44.0 V cut on the 2nd new sample. Worst case, the step lands just after a conversion, so the first affected sample is up to one 20 ms period later: worst-case latency about 2 samples, up to about 40 ms after the first affected sample plus up to 20 ms before it (about 60 ms). A single spike does not move the median across either cut. safety_ctrl debounce is additional and not included. EMA 1/4 is telemetry only.

## B5. Rev D nets (VERIFIED, schematic)
Source: Hardware Lead netlist, rev D PR #1 HEAD 64929a6, sheet 1 "Power Input & Automotive Protection".
- LV_OUT_SENSE: U4 pin 30 = PA6 (ADC12_INP3). Source +LV_IN_INV, F2 output side (J2 pins 1 and 18). R60 100k top, R61 5.1k 1% to GND, gain 5.1/105.1 = 0.04853 (= 51/1051). C52 100 nF, tau about 0.49 ms. D23 BAT54S clamps. Source impedance about 4.9 kOhm. Expected pin voltage with output on: 0.534 V at 11.0 V, 2.135 V at 44.0 V.
- OV_FAULT_MCU: U4 pin 86 = PD5, active-high. U8 TL431AQDBZRQ1, Q6 MMBT3906, net OV_FAULT, divider R58 100k / R59 150k, C51 10 nF. PD5 about 2.91 V tripped, 0 V idle, tau about 0.6 ms. PD5 belongs to WP2; recorded here only.
- Sample time: SMP = 111b = 810.5 ADC clock cycles (RM0468 Rev 3 sections 28.6.6/28.6.7), the longest setting, used for PA0, PA6 and VREFINT. DS13313 Rev 5 Table 84 (12-bit minimum sampling time vs RAIN) tabulates RAIN only up to 3300 Ohm, so the minimum sampling time for a 4.9 kOhm source is not tabulated; choosing the longest setting is a margin choice, and adequacy is UNVERIFIED until measured.

## B6. LV on/off decision removed (Lead ruling ask-exd4nw)
The ratio rule is owned by WP2 safety_ctrl and is not implemented in WP3. WP3 no longer applies any VBAT/2 threshold: VBAT_LV_READBACK_ON_NUM/DEN and the comparison are removed. WP3 publishes both scaled values through the existing v1.2 snapshot: vbat_median_mv (VBAT mV) with valid, lv_out_mv (LV_OUT mV) with lv_out_valid, and sample_seq. No field is missing, so no new public API and no new snapshot field.
The frozen revd_if_lv_readback_on(bool *on, bool *valid) is kept with its frozen signature but is retired: it is fail-safe and always sets *on = false, *valid = false and returns false (IO not OK). An earlier drop returned *valid = true with *on = false, which a boolean consumer would read as "confirmed OFF" and which could mask an LV stuck-on; that is fixed. This boolean can no longer express LV on/off; WP2 must use lv_out_mv / lv_out_valid from the snapshot. Recorded as a contract issue for v1.3 (see KC table): deprecate or redefine the boolean in revd_if.h.

## B7. OV figures (confirmed)
Hardware OV trip 44.40-49.01 V over the full range, 45.02 V the 25 degC minimum (architecture v1.4/v1.5 section 9). SAFETY_VBAT_CUT_MAX_MV 44000u unchanged. Software is not guaranteed to act before the hardware trip; acceptable under D11.

## B8. Contract issues for v1.3
| ID | Issue | Needed |
|---|---|---|
| KC-17 | No dedicated sticky AWD fast-fault getter; awd_event_count in the telemetry snapshot is sticky and serves as the indication | Optional read-only getter for the sticky AWD event |
| KC-LV-BOOL (LV boolean) | revd_if_lv_readback_on is retired per ask-exd4nw and returns fail-safe (*on = false, *valid = false, false). It can no longer express LV on/off after the ratio rule moved to WP2 | WP2 consumes lv_out_mv, lv_out_valid, vbat_median_mv, valid, sample_seq from the v1.2 snapshot; revd_if.h boolean to be deprecated or removed in v1.3. No new snapshot field needed. |


## Review phase A fixes (WP3-01..14)
- WP3-01: vbat_telemetry_compute_cal reads VBAT through vbat_if_get_mv() and rejects nominal == 0 (mv small relative to the gain, e.g. mv == 1 at gain 1050000) with VBAT_TEL_ERR_NOT_READY.
- WP3-02: calibration (gain, generation, calibrated) and rev D state are published through their own single-writer seqlocks. The ISR drops the median history when the calibration generation changes. The last scan time is the safety snapshot stamp_ms.
- WP3-03 / AC-W3-02: drv_adc_run.c touches only ADC1, ADC2 (including ADC12 common) and TIM6. include/vbat_bsp_if.h declares vbat_bsp_prestart_check() and vbat_bsp_pd5_read(); drv_adc_init() refuses to start if the pre-start check fails. Host stub: tests/vbat_bsp_stub.c.
- WP3-10 / AC-W3-01: the sticky AWD count is updated only inside the telemetry seqlock. safety_ctrl reads it through vbat_telemetry_get() until KC-17 adds a vbat_if accessor in v1.3 (DEV-307). lv_out_mv interim is DEV-306 (KC-20).
- WP3-14: WP3 state objects carry `__attribute__((section(".kdi1_vbat_state"), aligned(32)))`. Section name `.kdi1_vbat_state`, object alignment 32 bytes. WP1 should give the MPU region a size that is a power of two and at least the section size, with base aligned to that size. The linked section size is reported with the M7 build.
- WP3-08: closed. contracts/frozen/safety_ctrl.h synced to WP2.2 (sha256 6e2e0512981cc36b5ed0aa95be69e8820501ab81a3c8ffce94dc962ba1e51ac6) after WP2.2 Review PASS. WP2.2 safety_ctrl.h includes supervision_if.h, so contracts/include/supervision_if.h (sha256 df5a3765e5a8be48016826a86d0ac7cd336c5e7b3a9c350982cde2a844dbee1c) is vendored read-only.

## Bring-up condition (WP3-F-04): ADC source impedance vs sampling time
UNVERIFIED bring-up condition: DS13313 Rev 5 Table 80 (p.164-165) gives a 12-bit RAIN maximum of 1150 Ohm (TJ = 125 degC). The KDI-1 divider source impedance is about 4.85 kOhm (100 kOhm || 5.1 kOhm), above that limit. Whether the 810.5 ADC clock cycle sampling time settles for this source must be characterized on silicon with C52 fitted. Until then the sampling-time adequacy is UNVERIFIED.
