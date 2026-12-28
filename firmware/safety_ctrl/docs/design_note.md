# WP2 `safety_ctrl` — Design Note (Rev 4.2)

- **Product / Board:** Kestrel Drive Interface (KDI-1), STM32H723VGT6 (LQFP-100, 400 MHz VOS1), FreeRTOS, ISO 26262 ASIL D target
- **Controlled Load:** 48 V motor inverter LV feed (`LV_EN` on `PD3`, switched output `+LV_IN_INV`)
- **Baseline:** `architecture.md` v1.5 (KDI-1; §3, §7, §9, §10, §11.3, §12, §15, §22.1, §23 D7/D9/D11, §24), frozen contracts v1.2 (`contracts/include/{osal.h,supervision_if.h}`), `docs/deviations.md` (`DEV-001`..`DEV-006`)
- **References:** RM0468 Rev 3, DS13313 Rev 5, UM2331 Rev 9, `[INV-DOC-1]` (inverter documentation Rev 1.5), `[INV-DOC-2]` (inverter datasheet Rev 3), `[INV-DOC-3]` (CAN DBC), `[INV-DOC-4]` (vendor configuration tool manual).
- **Revision History:**
  - **Rev 4:** Consolidates all R1 (`ED-01`..`ED-21`), R2 (`ED-22`..`ED-31`, `AC-04`..`AC-06`), and Final Review (`FR-01`..`FR-11`) changes into one consistent document with zero stale Rev 2 contradictions.
  - **Rev 4.2 (WP2.2):** Updated architecture citations to v1.5 with section numbers (FR-14); added UV boundary test `11000/10999 mV` (FR-15); updated OV cut citation to `architecture.md` v1.5 §9 (D11 rationale, line 166; v1.4 rev history line 15 — Hardware Lead U8 TL431AQDBZRQ1 analysis, R50 100k / R53 5.9k / R57 150k, TI SGLS302G: trip 44.40–49.01 V incl. drift, lowest trip 44.4 V superseding v1.2 45.2 V) (FR-16, FR-25); changed REV_D=1 OV and unavailable diagnostics on `ENABLE` to request refusals (`SAFETY_REFUSE_OV_ACTIVE`, `SAFETY_REFUSE_REVD_DIAG_UNAVAILABLE`) and latched `SAFETY_FAULT_REVD_DIAG_UNAVAILABLE` if lost while energized (FR-17, FR-19); flipped `SAFETY_REQUIRE_UNLOCK_DEFAULT` to `true` per D7 (FR-18); line-keyed `scripts/cppcheck_allowlist.txt` in strict 4-field FR-12 format (FR-20); adopted frozen contracts v1.2 `supervision_verdict_t` (`SUPERVISION_PASS_ENC_TRUE/FALSE`, AC-W1-01) and added one-time pre-scheduler `safety_ctrl_bind_supervision_handle()` + per-cycle non-blocking `supervision_checkin_safety()` with `supervision_checkin_fail_count` in `safety_status_t`.
  - **Rev 4.1 (WP2.1):** Lowered `SAFETY_VBAT_CUT_MAX_MV` to `44000 mV` (previously above the lowest hardware OV trip) (architecture v1.2 section 9; hardware lead OV analysis (U8 TL431AQDBZRQ1, TI SGLS302G): lowest trip 45.2 V) so the software runtime over-voltage cut stays below the lowest hardware OV trip threshold (45.2–48.1 V, typ 46.54 V). Enable window (`11500..43000 mV`) and under-voltage cut (`11000 mV`) unchanged.

---

## 1. Scope & Ownership
WP2 `safety_ctrl` is the sole owner of:
1. The LV feed safety state machine (`SAFE_OFF`, `STANDBY_LV_OFF`, `LV_ENABLING`, `LV_ON`, `SHUTDOWN`, `FAULT_OFF`).
2. `PD3` (`LV_EN`) command decisions, with single-write-per-cycle semantics and `REQ_DISABLE` precedence over `REQ_ENABLE`.
3. Gated `IWDG1` refresh evaluation (1 ms gate check, 50 ms refresh decimation, seeded 7-step `CPU_SM_1` program-flow signature, and `monitor` verdict gate).
4. Rev D diagnostic hooks (`OV_FAULT_MCU` active-high hardware over-voltage input and `LV_OUT_SENSE` plausibility readback) compiled cleanly behind `SAFETY_CTRL_BOARD_REV_D`.

Out of scope for WP2 (owned by other work packages):
- `GPIOD_LCKR` coordinated lock, privileged FreeRTOS-MPU SVC gateways for `lv_output_set()` and `iwdg_if_refresh()`, and the `can_inv`-only `PD2` (`CAN_STB`) BSRR service (WP1). WP2 contains **no** `CAN_STB`/`PD2` code.
- VBAT ADC sampling and median-of-3 filtering (WP3).
- 48 V motor inverter CAN protocol (`can_inv`, `svc_can_inverter*`, `app_inv_host`, WP4).
- Independent supervision task `monitor` (WP7).

---

## 2. State Machine & Transition Matrix

### 2.1 States
| Enum | Value | `PD3` (`LV_EN`) | Description |
|---|---:|---|---|
| `SAFETY_STATE_SAFE_OFF` | 0 | LOW (0) | Post-reset state. Waits for startup self-test pass AND first fresh `monitor` pass (T1). Startup IWDG grace `< 150 ms` applies here ONLY. |
| `SAFETY_STATE_STANDBY_LV_OFF` | 1 | LOW (0) | Ready with LV off. Tracks VBAT `sample_seq` freshness (WP2-FR-09) and validates `ENABLE` guards. |
| `SAFETY_STATE_LV_ENABLING` | 2 | HIGH (1) | LV energized; waiting up to `SAFETY_T_BOOT_MS` (5000 ms, `[INV-DOC-1]`) for `inverter_if_telemetry_present()`. |
| `SAFETY_STATE_LV_ON` | 3 | HIGH (1) | Normal energized operation; monitors VBAT, inverter fault (if `inv_fault_cuts_feed`), supervision, runtime self-test, `GPIO_SM_0`, and Rev D diagnostics. |
| `SAFETY_STATE_SHUTDOWN` | 4 | HIGH (1) | Graceful disable: calls `inverter_if_send_disable()` and waits for `inverter_if_is_disabled_state()` or `SAFETY_T_SHUTDOWN_MS` (2000 ms, UNVERIFIED). |
| `SAFETY_STATE_FAULT_OFF` | 5 | LOW (0) | Latched safe fault state. Clearable via `SERVICE_PORT` `CLEAR_FAULT` ONLY when cause is inactive and no reset-only fault is latched. |

### 2.2 Complete 6×4 State × Request Matrix (Plus `UNLOCK`/`LOCK` and `default:`)
- **`REQ_ENABLE`:** Accepted only in `STANDBY_LV_OFF` when source is in `allowed_sources_mask`, unlocked (if `require_unlock`), VBAT I/O OK + valid + `sample_seq` fresh (`<= 60 ms`, WP2-FR-09), and `11500..43000 mV`. Refused in `SAFE_OFF` (`MONITOR_NOT_READY`), `LV_ENABLING`/`LV_ON`/`SHUTDOWN` (`WRONG_STATE`), and `FAULT_OFF` (`FAULT_LATCHED`).
- **`REQ_DISABLE`:** Accepted from any valid `safety_source_t` (`< SAFETY_SRC_COUNT`). In `LV_ENABLING` -> `STANDBY_LV_OFF` (PD3 LOW); in `LV_ON` -> `SHUTDOWN` (sends inverter disable); in `STANDBY_LV_OFF`/`SHUTDOWN`/`FAULT_OFF` -> stays safe (`REFUSE_NONE`); invalid source -> `DISALLOWED_SOURCE`. In any cycle with both `REQ_ENABLE` and `REQ_DISABLE`, `REQ_DISABLE` wins unconditionally (ED-08).
- **`REQ_CLEAR_FAULT`:** Valid only in `FAULT_OFF` from `SAFETY_CLEAR_FAULT_SOURCES_MASK` (`SERVICE_PORT` = `0x00000001u` by default); `WRONG_STATE` in all other states. Refused with `NON_CLEARABLE_FAULT` if `!init_valid`, `grace_expired`, `SAFETY_FAULT_SELFTEST`, or `SAFETY_FAULT_INTERNAL` is latched (ED-28, WP2-FR-03 — reset-only). Refused with `CAUSE_STILL_ACTIVE` if any fault cause remains active.
- **`REQ_UNLOCK` / `REQ_LOCK`:** Accepted from `allowed_sources_mask` in any non-faulting cycle (ED-18).
- **`default:` (invalid state):** Mandatory defensive recovery (ED-01) -> `SAFETY_STATE_FAULT_OFF`, latches `SAFETY_FAULT_INTERNAL`, drives `PD3 = LOW`, sets `out->invalid_state_hit = true`, and withholds IWDG refresh.

### 2.3 Immediate-Cut Faults & `SHUTDOWN` Override (T11, ED-10)
- In `SHUTDOWN`, all immediate-cut faults (VBAT UV/OV/invalid, supervision, runtime self-test, internal/`GPIO_SM_0`, Rev D `OV_FAULT`/plausibility) immediately force `FAULT_OFF` and `PD3 = LOW`.
- `inv_fault_active` is excluded from T11 in `SHUTDOWN` so a normal inverter fault during graceful shutdown completes `SHUTDOWN` cleanly.
- `inverter_if_is_disabled_state()` MUST return `false` whenever `inverter_if_telemetry_present()` is `false` (ED-10).

---

## 3. VBAT Monitoring & Reaction-Time Derivation (AC-01, AC-05, ED-29, FR-09)
- **Thresholds (Lead rulings, `architecture.md` v1.5 §9, §10, §12, §23 D11):**
  - Enable window: `11500..43000 mV` (`SAFETY_VBAT_ENABLE_MIN_MV` / `MAX_MV`).
  - Runtime cut: `< 11000 mV` (`SAFETY_FAULT_VBAT_UNDERVOLT`) or `> 44000 mV` (`SAFETY_FAULT_VBAT_OVERVOLT`; `architecture.md` v1.5 §9 D11 rationale line 166 & v1.4 rev history line 15 — Hardware Lead U8 TL431AQDBZRQ1 analysis, R50 100k / R53 5.9k / R57 150k, TI SGLS302G: trip 44.40–49.01 V incl. drift, lowest trip 44.4 V superseding earlier 45.2 V figure). HW OV trip 44.40–49.01 V full range, 45.02 V min at 25 °C (arch v1.5 §9); SW not guaranteed to act before HW trip, acceptable under D11.
- **WP3 Contract (`AC-05`, `ED-29`):** `vbat_if_get_mv(&mv, &sample_seq, &valid)` delivers WP3's **unsmoothed median-of-3** value (no EMA; EMA is telemetry-only). `sample_seq` starts at `1u` after boot (`0u` is reserved for `lv_sm_init()`).
- **Debounce & Staleness:** `lv_sm_init()` initializes `last_vbat_seq_sm3 = 0u` and `last_vbat_seq_ms_sm3 = init_ms`. Runtime VBAT cuts after `3` consecutive **new** (`sample_seq != last_vbat_seq`) out-of-range samples. If no new `sample_seq` arrives for `> 60 ms` (`SAFETY_VBAT_STALE_MS`), `SAFETY_FAULT_VBAT_INVALID` latches immediately (and in `STANDBY_LV_OFF`, `ENABLE` is refused with `SAFETY_REFUSE_VBAT_INVALID`, WP2-FR-09).
- **Worst-Case Software Reaction Time (UNVERIFIED derivation):** up to `20 ms` to complete median-of-3 window + `3 × 20 ms = 60 ms` for 3 new out-of-range samples + `1 ms` `safety_ctrl` step = **~81 ms** (**UNVERIFIED** until WP3 ADC cadence is measured on hardware).

---

## 4. Safety Mechanisms (`RAM_SM_3`, Config CRC, Booleans, `GPIO_SM_0`)
- **`RAM_SM_3` (UM2331):** Every safety-relevant state variable, timer, counter, and flag is stored as `safety_sm3_u32_t { volatile uint32_t val; volatile uint32_t inv; }` read/written with `SAFETY_COMPILER_BARRIER()` (`DEV-005`) so `-O2` cannot elide consistency checks.
- **Asymmetric Canonical Booleans (WP2-ED-26):**
  - `SAFETY_BOOL_TRUE  = 0xA5A55A5Au` (`inv = 0x5A5AA5A5u`)
  - `SAFETY_BOOL_FALSE = 0x3C3CC3C3u` (`inv = 0xC3C33C3Cu`)
  - Hamming distance 16; neither is the bitwise complement of the other (word swap cannot flip `FALSE` into `TRUE`). `safety_sm3_read_bool()` faults unless `(v ^ inv) == 0xFFFFFFFFu` **and** `v` is canonical `TRUE` or `FALSE`.
- **Config CRC-32 (ED-06, ED-07):** `safety_ctrl_cfg_t` is validated in `lv_sm_init()` (`cfg != NULL`, `allowed_sources_mask != 0u`, `(allowed_sources_mask & ~0x0Fu) == 0u`) and protected by `cfg_crc_sm3` verified every 1 ms cycle.
- **Unified `init_valid_sm3` (ED-30):** Both `lv_sm_t` and `safety_ctrl.c` track `init_valid_sm3` in `RAM_SM_3`; invalid init or failed boot `GPIO_SM_0` latches reset-only `FAULT_OFF` (`SAFETY_FAULT_INTERNAL`).
- **`GPIO_SM_0` & Atomic Target Writes (TSR-01, ED-11, WP2-FR-01):**
  - `GPIOD` base `0x58020C00u` (RM0468 Rev 3 Table 8 p.135); `BSRR` offset `0x18` (`BR3 = bit 19`, `BS3 = bit 3`, RM0468 §11.4.7); `MODER3` bits `[7:6] = 01` (§11.4.1); `OTYPER3 = 0` (§11.4.2); `PUPDR3 = 00` (§11.4.4).
  - `lv_output_regs_init_safe()` presets `PD3` LOW via `BSRR.BR3` + `__DSB()` **before** switching `MODER3` to output + `__DSB()`.
  - **WP2-FR-01:** On target (`SAFETY_CTRL_TARGET_STM32H7`), `lv_output_regs_set()` and `lv_output_regs_init_safe()` write **`GPIOD->BSRR` ONLY** (zero non-atomic RMW on shared `GPIOD->ODR`; host-only `ODR` mirror is guarded by `#ifndef SAFETY_CTRL_TARGET_STM32H7`). Verified on Cortex-M7 `-O2` disassembly.
  - `lv_output_verify_config(expected_on)` checks `MODER3 == 01`, `OT3 == 0`, `PUPDR3 == 00`, `ODR3 == expected` at init and every `SAFETY_GPIO_VERIFY_PERIOD_MS` (100 ms, UNVERIFIED).

---

### 4.1 MPU Section Placement & TSR-02 SVC Gateways (`WP2-L4-01`, `WP2-L4-02`, `WP2-L5-01`, Lead `ask-rnbx5r` / `ask-kdk6b5`)
- **MPU Section Placement (`WP2-L4-01`):** Under `SAFETY_CTRL_TARGET_STM32H7`, all WP2 module static state in `src/safety_ctrl.c` is placed in `.safety_ctrl_data` (`0x20005000`, 2 KB, `KDI1_SAFETY_CTRL_DATA`, RW for `safety_ctrl` only), and the seqlock snapshot buffer/indices (`s_snap_buf`, `s_snap_idx`, `s_snap_seq`) are placed in `.safety_snapshot` (`0x20006400`, 512 B, `KDI1_SAFETY_SNAPSHOT`, RW for `safety_ctrl`, RO for `can_inv`/`monitor`/`service`). Standalone `src/safety_ctrl_task.c` stack/TCB stay outside `.safety_ctrl_data` because WP1 `app_init.c` owns target task creation and stack regions.
- **TSR-02 PD3 Write SVC Gateway (`WP2-L4-02`):** Under `SAFETY_CTRL_TARGET_STM32H7`, `lv_output_set(bool on)` routes PD3 writes through WP1's privileged FreeRTOS-MPU SVC wrapper `bsp_svc_call(BSP_SVC_ID_LV_OUTPUT_SET, on ? 1u : 0u)` (SVC `#0xC0`), with zero direct GPIOD stores from unprivileged `safety_ctrl`. `lv_output_regs_*` (including BSRR-only `lv_output_regs_set`) remain for privileged boot `lv_output_init_safe`, WP1's SVC handler, and host tests.
- **TSR-02 GPIO_SM_0 Read-Back SVC Gateway (`WP2-L5-01`):** GPIOD (`0x58020C00`) remains strictly privileged-only (`architecture.md` §11.1, zero unprivileged GPIOD MPU region). Runtime `lv_output_verify_config(bool expected_on)` called from `safety_ctrl_step()` routes through WP1's privileged SVC gateway `bsp_svc_call(BSP_SVC_ID_LV_OUTPUT_VERIFY, expected_on ? 1u : 0u) == BSP_SVC_OK_TRUE` (SVC `#0xCA`, `safety_ctrl` only; WP1 full-image integration binding). Pre-scheduler `safety_ctrl_init()` calls privileged boot-only `lv_output_verify_config_boot(false)` so boot does not trap via SVC before `vTaskStartScheduler()`.

## 5. Watchdog Gate, Program-Flow Signature & IWDG Timing

### 5.1 IWDG Cadence, Window & Debug Freeze (ED-12, ED-22, ED-24, AC-04, AC-06)
- **Supervision-to-Reset:** **~368 ms** worst case (derived: `150 ms` max monitor verdict age + `~218 ms` worst-case `IWDG1` timeout at `fLSI_min = 29.4 kHz`, DS13313 Rev 5).
- **Boot Handoff (`AC-06`, `ED-22`):** WP1 writes `IWDG_WINR` (~25 ms closed window, UNVERIFIED) **after** startup self-tests and immediately before `safety_ctrl_init()` / `vTaskStartScheduler()`. `watchdog_gate_init()` sets `last_refresh_ms = boot_ms` (`t0_ms`), so the first refresh lands at `t0_ms + 50 ms` (cleanly inside the `27.2..190.5 ms` open window; no first-cycle refresh).
- **Startup Grace (`ED-03`, `ED-28`):** Strictly `< 150 ms` in `SAFE_OFF` only. Expiry (`>= 150 ms` without a monitor report) latches `grace_expired = true` -> `SAFETY_FAULT_SUPERVISION` -> `FAULT_OFF`, clearable **only on reset**; a late `pass == true` cannot recover to `STANDBY_LV_OFF`.
- **Verdict Freshness & Defense-in-Depth (`ED-04`, `WP2-FR-02`, `WP2-FR-09`):** Every verdict is timestamped; age `> 150 ms` or any `false` verdict latches fail and withholds refresh. `watchdog_gate_eval()` explicitly checks `pass && (age_ms <= 150 ms)`, and `safety_ctrl_step()` checks `(!flow_ok) || (!pre_ok) || (!wg_out.ram_ok)` so any `RAM_SM_3` fault (including `s_wg.last_refresh_ms`) immediately cuts `PD3 = LOW` and latches `FAULT_OFF`.
- **IWDG Debug Freeze Guard (`AC-04`, `ED-24`):** `DBGMCU_APB4FZ1` offset `0x054`, bit 18 (`IWDG1`), reset `0x0000 0000` (RM0468 Rev 3 p.3233) is allowed in DEBUG builds only, enforced in `include/safety_ctrl.h` via `PLATFORM_IWDG_DEBUG_FREEZE` (default `0`), mutually exclusive `BUILD_PROFILE_DEBUG` / `BUILD_PROFILE_RELEASE`, and `#error` if freeze is enabled outside DEBUG. Verified by 5 automated negative/positive compile tests in `scripts/build_host.sh`.

### 5.2 7-Step Program-Flow Signature (`CPU_SM_1`, ED-13, ED-23, ED-30)
- `PF_SEED = 0x5A3C96E1u`, `sig = rotl5(sig) ^ k_pf_magic[step]`, stored in `RAM_SM_3`.
- 7 unconditional gated checkpoints (`0..6`): `CYCLE_BEGIN`, `SAMPLE_INPUTS`, `DRAIN_QUEUES`, `SM_FAULT_EVAL`, `SM_TRANSITION`, `APPLY_OUTPUT`, `WDG_EVAL` (`PF_EXPECTED_FINAL = 0x7E40688Au`).
- `program_flow_mark()` bounds-checks `step < PF_STEP_COUNT` and poisons `sig = 0u` on out-of-range input.
- Signature is verified and reset immediately after `PF_STEP_WDG_EVAL` to gate `iwdg_if_refresh()`; RO snapshot publication happens **after** the IWDG decision, outside the signature.

---

## 6. RTOS Concurrency, MPU Isolation & Interfaces (ED-05, ED-19, ED-25, ED-27, FR-08, FR-10)
- **Task & Queues:** `safety_ctrl_task` runs at priority 6, period 1 ms, static stack `512u` words (2048 B), isolated in `src/safety_ctrl_task.c` (`DEV-002`, `DEV-006`).
  - Static request queue: depth 8 (`SAFETY_CTRL_QUEUE_DEPTH`), drained with bounded loop and `REQ_DISABLE` precedence.
  - Static monitor verdict queue: depth 4 (`SAFETY_CTRL_MON_QUEUE_DEPTH`), sole supervision input (task check-in API removed per `ED-25`). Drained with a bounded `for (i = 0; i < 4; i++)` loop (WP2-FR-08); any `false` verdict latches fail; queue-full falls through to the 150 ms staleness rule (`ED-27`).
- **Seqlock-Protected RO Double-Buffered Snapshot (`ED-05`, `ED-25`):**
  - `s_snap_buf[2]` + `volatile uint32_t s_snap_idx` + `volatile uint32_t s_snap_seq` with `SAFETY_DMB()` barriers.
  - Writer increments `s_snap_seq` odd before copying to inactive slot and even after updating `s_snap_idx`.
  - Readers retry up to `SAFETY_SNAPSHOT_MAX_RETRIES = 4u` times without `taskENTER_CRITICAL()`; on exhaustion, return defined safe fallback (`SAFETY_STATE_FAULT_OFF`, `SAFETY_FAULT_INTERNAL`, `lv_commanded = false`).
- **Public API (`include/safety_ctrl.h`):** `safety_ctrl_init`, `safety_ctrl_bind_supervision_handle`, `safety_ctrl_task`, `safety_ctrl_request`, `safety_ctrl_clear_fault`, `safety_ctrl_set_unlock`, `safety_ctrl_monitor_verdict`, `safety_ctrl_get_state`, `safety_ctrl_sequence`, `safety_ctrl_get_status` (and `safety_ctrl_start_task` under `SAFETY_CTRL_USE_FREERTOS`). `safety_ctrl_step()` is internal in `src/safety_ctrl_internal.h` (ED-19).
- **External Interfaces (`include/*_if.h`):** `inverter_if.h`, `vbat_if.h`, `lv_output_if.h`, `revd_if.h`, `iwdg_if.h`, `time_if.h`, `selftest_if.h` (all non-blocking, bounded WCET, zero dynamic allocation, ED-15).
- **Internal Struct Grouping (WP2-FR-10):** `watchdog_gate_peek_monitor()` outputs via `watchdog_monitor_status_t *out` (with explicit `NULL` checks, WP2-FR-07).

### 6.1 Cortex-M7 `-O2` Static Stack Usage (WP2-FR-26, WP2-FR-27)
Derived from `arm-none-eabi-gcc -mcpu=cortex-m7 -mthumb -mfpu=fpv5-d16 -mfloat-abi=hard -O2 -DBUILD_PROFILE_RELEASE -DSAFETY_CTRL_TARGET_STM32H7 -fstack-usage -fcallgraph-info=su` across all 7 production TUs (all frames `static`, 0 dynamic/unbounded frames):

| Build Variant | Worst Static Call Chain (Frame Bytes) | Worst Static Total | Task Stack Budget | Static Utilization / Margin |
|---|---|---:|---:|---:|
| `SAFETY_CTRL_BOARD_REV_D=0` | `safety_ctrl_task` (0 B) -> `safety_ctrl_step` (216 B) -> `lv_sm_step` (96 B) -> `lv_sm_collect_faults.constprop` (72 B) -> `safety_sm3_read_acc` (4 B) | **388 B** | 2048 B (`512u` words) | 18.9% (1660 B margin) |
| `SAFETY_CTRL_BOARD_REV_D=1` | `safety_ctrl_task` (0 B) -> `safety_ctrl_step` (232 B) -> `lv_sm_step` (96 B) -> `lv_sm_collect_faults.constprop` (80 B) -> `lv_sm_eval_plausibility` (72 B) -> `safety_sm3_read_acc` (4 B) | **484 B** | 2048 B (`512u` words) | 23.6% (1564 B margin) |

- **Secondary entry points (both revs):** `safety_ctrl_init` -> `lv_sm_force_internal_fault` -> `lv_sm_enter_fault` = `72 + 32 + 24 = 128 B`; `safety_ctrl_get_status` -> `safety_read_snapshot` = `8 + 88 = 96 B`.
- **Method & limits (UNVERIFIED on target):** Static `.su` + `-fcallgraph-info=su` analysis over WP2 TUs only. Excludes FreeRTOS context-switch / SVC gateway frames, nested ISR frames, external `*_if` / `vbat_telemetry_get` / `supervision_checkin_safety` callee stacks, and any indirect calls. Target stack headroom remains **UNVERIFIED** until full-firmware ELF link and bench high-water-mark measurement.

---

### 6.2 Bounded Loops & Host-Only Test Seams
- **Bounded-loop inventory & mutant proof:** Every production loop (seqlock retry, request/monitor queue drains, CRC-32 byte/bit loops, and the FreeRTOS infinite task loop) with its `±1` / `<=` mutant results and equivalence proofs is documented in `docs/bounded_loops.md`.
- **Host-only test seams (`#ifdef SAFETY_CTRL_TEST_HOOKS`):** `safety_ctrl_test_set_snap_tear()`, `safety_ctrl_test_set_snap_tear_left()`, `safety_ctrl_test_snap_attempts()`, and `safety_ctrl_test_clear_snap_attempts()` allow deterministic partial-tear and attempt-count verification on host. `SAFETY_CTRL_TEST_HOOKS` is forbidden in `BUILD_PROFILE_RELEASE` via `#error`, and Cortex-M7 `-O2 RELEASE` objects are proven byte-identical to the frozen build.

---

## 7. Deviations
All MISRA C:2012 and CERT C deviations (`DEV-001`..`DEV-006`), inline suppressions, and Dir 4.7 discard notes are maintained canonically in `docs/deviations.md` and enforced automatically by `scripts/cppcheck_allowlist.txt` in `scripts/build_host.sh`.

---

## 8. Unverified / Pending Items
- **Target hardware & integration:** Real STM32H723 execution, WP1 FreeRTOS-MPU SVC gateways and `GPIOD_LCKR`, full linker map, target ISR/RTOS stack headroom, and 1 ms WCET.
- **UNVERIFIED named constants:** `SAFETY_T_SHUTDOWN_MS` (2000 ms), `SAFETY_T_SETTLE_MS` (50 ms), `SAFETY_T_PLAUS_MS` (100 ms), `SAFETY_T_RUNTIME_SELFTEST_MS` (1000 ms), `SAFETY_GPIO_VERIFY_PERIOD_MS` (100 ms), VBAT software reaction (~81 ms), and WP1 `IWDG_WINR` (~25 ms).
- **Locked product defaults (`architecture.md` v1.5 §23 D7, D9):** `SAFETY_REQUIRE_UNLOCK_DEFAULT = true` (D7), `SAFETY_INV_FAULT_CUTS_FEED_DEFAULT = true` (D9).


### Rev D Pin Assignments (Per KDI-1 Rev D Schematic — Hardware Lead; Not Yet Verified Against Schematic)
- **`OV_FAULT_MCU`:** `PD5` (`EXTI5`), active-high, rising-edge; ~2.9 V when tripped via `R58`/`R59` divider, `C51 = 10 nF` (`include/revd_if.h`: `REVD_OV_FAULT_*`).
- **`LV_OUT_SENSE` (`+LV_IN_INV` readback):** `PA6` (`ADC12_INP3`), divider `R60 = 100 kOhm` / `R61 = 5.1 kOhm`, exact integer gain ratio `51 / 1051 = 0.048525` (reported as `0.04853`), `C52 = 100 nF`, same longest ADC sample time as `PA0` (810.5 cycles per `architecture.md` v1.5 §9, §22.1 & DS13313 Table 80 p.164; WP3 register-code macro TBD).
- **Pinmap cross-check:** Both `PD5` and `PA6` are unconnected (NC) in rev C `pinmap.md` §2 — zero conflicts. ADC/EXTI peripheral setup stays behind `revd_if`; `safety_ctrl` consumes boolean readback only.

### Rev D LV_OUT_SENSE Plausibility Ratio Rule (ask-exd4nw, DEV-007)
- **Hardware basis:** Hardware Lead rev D netlist `64929a6`, sheet 1, `R60 = 100 kOhm / R61 = 5.1 kOhm / C52 = 100 nF` (gain `0.04853`).
- **Signal sources (frozen contracts v1.2):** `V_LV` comes from `vbat_telemetry_get().lv_out_mv` (along with `valid`, `lv_out_valid`, and `sample_seq`), pending a Lead ruling (KC-20 candidate). `V_BAT` comes from `vbat_if_get_mv()` (WP3's unsmoothed median-of-3 VBAT, aligned with `vbat_telemetry_get().vbat_median_mv`).
- **Classification (64-bit integer math, no floats, no division):** Evaluated only while VBAT is valid, fresh (`<= 60 ms`), and `>= 11000 mV`, and `LV_OUT_SENSE` is valid and fresh (`<= 60 ms`). Otherwise `INDETERMINATE` (holds last classified state).
  - `ON` iff `V_LV * 5 >= V_BAT * 4`.
  - `OFF` iff `V_LV * 5 <= V_BAT`.
  - Otherwise `INDETERMINATE`.
- **Commanded ON (`LV_ENABLING`, `LV_ON`, `SHUTDOWN`):** `OFF` or `INDETERMINATE` persisting `> SAFETY_T_LV_PLAUS_PERSIST_MS` (`500 ms`, UNVERIFIED, `DEV-007`) latches `SAFETY_FAULT_LV_PLAUSIBILITY` -> `FAULT_OFF` with `PD3 = LOW`.
- **Commanded OFF (`STANDBY_LV_OFF`):** Blanked for `SAFETY_T_LV_OFF_BLANK_MS` (`500 ms`, UNVERIFIED, `DEV-007`) after `PD3` goes LOW using wrap-safe `(uint32_t)(now_ms - t_off)`. After blanking (`> 500 ms`): if `!samples_valid` (`INDETERMINATE`), persisting `> 500 ms` latches `SAFETY_FAULT_LV_STUCK_ON` -> `FAULT_OFF` (reset-only); if samples are valid and `VBAT < 11000 mV`, the ratio check is skipped and `plaus_active` is reset (`WP2-FR-23`); if samples are valid and `VBAT >= 11000 mV`, `V_LV * 5 > V_BAT` immediately latches `SAFETY_FAULT_LV_STUCK_ON` -> `FAULT_OFF` (reset-only, blocks enable until reset).
- **Accepted limit (`WP2-FR-23`, Lead `ask-zgz6nu`):** Stuck-on cannot be detected below `11.0 V` (`11000 mV`) with LV commanded OFF.
