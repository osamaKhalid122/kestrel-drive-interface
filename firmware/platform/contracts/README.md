# KDI-1 Frozen Interface Contract Pack (v1.2)

Baseline: Kestrel Drive Interface (KDI-1) firmware architecture v1.5 (STM32H723VGT6, FreeRTOS-MPU at 400 MHz, MISRA C:2012 + CERT C).

This folder holds the frozen cross-WP C headers (`include/`), host unit-test stubs (`stubs/`), and a strict compile/static-analysis check (`check.sh`) so WP1 and WP3–WP8 can be built and unit-tested in parallel without touching each other's folders.

## Changelog
| Version | Date | Changes / Review Traceability |
|---|---|---|
| v1.0 | 2026-12-28 | Initial frozen contract pack (`CD-01`..`CD-11`), host stubs, and `check.sh`. |
| v1.2 | 2026-12-28 | Closed v1.1 re-review findings (`KC-11`..`KC-13`): **KC-11** added `osal_task_handle_t osal_task_current(void)` to `osal.h` (task context only, O(1); WP1 implements with `xTaskGetCurrentTaskHandle`) and wired `supervision_checkin_safety()` stub to compare against it; **KC-12a** added `bool osal_scheduler_started(void)` to `osal.h` and specified that `supervision_register_safety_task()` returns `SUPERVISION_ERR_UNAUTHORIZED` after scheduler start or on an already-bound slot (slots sealed read-only after init); **KC-12b** documented wrap-safe verdict freshness rule `(uint32_t)(now_ms - ts_ms) <= SUPERVISION_VERDICT_MAX_AGE_MS` (`150u`, age > 150 is fail, matching WP2 ED-04); **KC-13** `check.sh` now exits non-zero whenever `SKIP > 0`, with an opt-in `--allow-skip` flag for local-only runs (forbidden in CI). |
| v1.1 | 2026-12-28 | Closed all early-review findings (`KC-01`..`KC-10`, `AC-09`, `AC-W1-01`): **KC-01** removed `osal_critical_enter/exit` from public `osal.h` (privileged BSP only; CD-12); **KC-02** `vbat_telemetry_set_cal` and `compute_cal` self-check `safety_ctrl_get_state()` for `SAFE_OFF`/`STANDBY_LV_OFF`/`FAULT_OFF` (CD-15); **KC-03** removed `can_inv_set_lv_active` (WP4 polls `safety_ctrl_get_state()`); **KC-04** forbade `OSAL_WAIT_FOREVER` in safety tasks and added `CAN_INV_EEPROM_MAX_TIMEOUT_MS = 100u` (CD-14); **KC-05** aligned comments to ±5% (CD-03), read-only EEPROM (CD-04), and architecture v1.5; **KC-06 / AC-W1-01** split safety/QM check-in with pre-scheduler bound `supervision_handle_t`, made `supervision_verdict_t` the single canonical verdict type queued by WP1 `bsp_verdict_q` with `SUPERVISION_PASS_ENC_TRUE (0xA5A55A5Au)` / `SUPERVISION_PASS_ENC_FALSE (0x3C3CC3C3u)`, and documented drain-all / non-canonical-fail / 150 ms staleness consumer semantics (CD-13); **KC-07** hardened `check.sh` (C99+C11, stricter flags, WP2 include-order, M7 standalone, clang-tidy, cppcheck+MISRA); **KC-08** typed `can_inv_bus_cfg_t.bitrate_bps` as `can_inv_bitrate_t` and removed unused v1 EEPROM_SET IDs; **KC-09** added `ETH_IF_MAX_PAYLOAD = 1472u`, `SVC_TOKEN_MAX_LEN = 32u`, and rejected `session_timeout_ms == 0`; **KC-10** added `telemetry_safety_summary_t` `_Static_assert` lockstep with `safety_ctrl.h` and noted internal-only log struct; **AC-09** added `SUPERVISION_QM_DEADLINE_MS = 1000u`. |

## Freeze Rule
- Every header in `include/` is **frozen**.
- Workers copy these headers into their WP tree as read-only inputs and MUST NOT edit them locally.
- Any signature, constant, or semantic change requires a written proposal to the Firmware Lead, Lead approval, and a single versioned update here.

## Header Inventory and Ownership

### Contract Pack Headers (`contracts/include/`)
| Header | Owner / Implementer WP | Consumer WPs | Notes |
|---|---|---|---|
| `osal.h` | **WP1 Platform** | WP2, WP3, WP4, WP5, WP6, WP7 | **Sole OSAL header** for KDI-1 (Lead decision; D2). Implemented on FreeRTOS-MPU with static allocation only (`configSUPPORT_DYNAMIC_ALLOCATION = 0`). No public critical-section API (CD-12); WP1 privileged critical sections must fault (MemManage/HardFault) if reached unprivileged. |
| `vbat_telemetry_if.h` | **WP3 VBAT** | WP6, WP7 | EMA telemetry, VDDA/gain snapshot, and one-point calibration (±5%, LV-off self-checked via `safety_ctrl_get_state()`; sec 9, D11, CD-03, CD-15). Safety median-of-3 path stays in WP2's frozen `vbat_if.h`. |
| `can_inv_if.h` | **WP4 CAN** | WP6, WP7 (and WP2 via `inverter_if.h`) | Supervisory CAN interface for the 48 V motor inverter (D5: Disable 0x00, Clear Faults 0xFF, read-only EEPROM get). Consumes WP1's `bsp_pd2.h` and `bsp_svc.h`; polls `safety_ctrl_get_state()` for PD2 control (KC-03). |
| `eth_if.h` | **WP5 Ethernet** | WP6, WP7 | DP83TC812 100BASE-T1 link bring-up, role select, and MDIO dump only (sec 8). No LV enable or control authority (D7). |
| `service_port_if.h` | **WP6 Service Port** | WP1/app integration, WP7 | Shared USB CDC + UART3 ASCII command table, D7 5 s mandatory unlock, and D6 30 s session timeout (`0` rejected). |
| `supervision_if.h` | **WP7 Supervision** | WP1, WP2, WP4, WP5, WP6 | Split safety/QM check-in (`supervision_handle_t` + `supervision_checkin_qm()`), **single canonical** `supervision_verdict_t` (AC-W1-01; queued by WP1 `bsp_verdict_q`), QM degradation (1000 ms deadline), LED patterns (PE5/PE6), and static ring-buffer logging. Verdict queue storage stays in WP1. |
| `telemetry_if.h` | **WP7 Supervision** | WP6 (and future WP5 publisher) | Unified read-only status snapshot aggregating WP1–WP7 read-only views, with `_Static_assert` lockstep to `safety_ctrl.h`. |

### Existing Frozen / WP1-Owned Headers (Not Duplicated Here)
| Source Tree | Headers | Owner / Implementer | Consumers |
|---|---|---|---|
| WP2 (`safety_ctrl/include/`) | `safety_ctrl.h` | WP2 Safety Ctrl | WP1, WP3, WP4, WP6, WP7 |
| WP2 (`safety_ctrl/include/`) | `vbat_if.h` | **WP3 VBAT** | WP2 Safety Ctrl |
| WP2 (`safety_ctrl/include/`) | `inverter_if.h` | **WP4 CAN** | WP2 Safety Ctrl |
| WP2 (`safety_ctrl/include/`) | `lv_output_if.h`, `iwdg_if.h`, `time_if.h`, `selftest_if.h`, `revd_if.h` | **WP1 Platform** (with WP3 feeding PA6 to `revd_if.h`) | WP2 Safety Ctrl |
| WP1 (`platform/include/`) | `bsp_config.h`, `bsp_config_block.h`, `bsp_clock.h`, `bsp_mpu.h`, `bsp_pins.h`, `bsp_pd2.h`, `bsp_svc.h`, `bsp_verdict_q.h` (queues `supervision_verdict_t` per AC-W1-01) | **WP1 Platform** | WP2–WP7 as applicable |

## Host Stubs and Verification
- `stubs/*.c` + `stubs/contract_stubs.h`: deterministic host fakes for every header in `include/`, with reset and injection helpers so each WP can run isolated Unity unit tests.
- Run `./check.sh` to verify C99 and C11 standalone self-containment, strict warnings, linked smoke test, WP2 include-order check (both orders + `_Static_assert` lockstep), Cortex-M7 cross-compile, `clang-tidy` (`cert-*,bugprone-*`), and `cppcheck` with the MISRA addon. Missing optional tools print `SKIP`, are not counted as passes, and cause `check.sh` to **exit non-zero** by default (KC-13). For local-only developer runs, `--allow-skip` may be passed; **CI must never pass `--allow-skip`**.

## DECISIONS Table

| ID | Header | Topic | Chosen Safe Option | Rationale / Citation |
|---|---|---|---|---|
| CD-01 | `osal.h` | Opaque static control-block storage sizes | `OSAL_TASK_STORAGE_WORDS = 64` (256 B), `QUEUE/MUTEX/SEM = 32` (128 B) | Hides `<FreeRTOS.h>` from consumers per D2; WP1 enforces `_Static_assert(sizeof(Static*_t) <= sizeof(osal_*_storage_t))` against the pinned FreeRTOS-MPU build. |
| CD-02 | `osal.h` | Kernel surface area | Static task/queue/mutex/binary-sem create, `osal_task_current`, `osal_scheduler_started`, `delay_until_ms`, `tick_ms`, ISR queue-send & sem-give only (no public critical section; see CD-12) | Matches D2 ("limited to the services we use"), prevents dynamic allocation, and removes the unprivileged MPU BASEPRI trap (KC-01). |
| CD-03 | `vbat_telemetry_if.h` | One-point calibration gain bounds | `VBAT_TEL_GAIN_MIN_PPM = 950000` (-5%) to `MAX_PPM = 1050000` (+5%), self-checked against `safety_ctrl_get_state()` (see CD-15) | Covers +1.92%/-1.886% divider worst case plus ADC/VREFINT error with margin and rejects grosser entry errors (arch v1.5 sec 9, D11). |
| CD-04 | `can_inv_if.h` | Supervisory command surface (D5 vs sec 15) | Only `Disable` (0x00), `Clear Faults` (0xFF, gated to `FAULTED`), and read-only EEPROM get (gated to `READY_TO_SWITCH`). `can_inv_eeprom_set()` always returns `CAN_INV_ERR_UNSUPPORTED` in v1. No torque or velocity. | Least privilege (arch v1.5 D5); supervisory node does not write inverter configuration in v1. |
| CD-05 | `can_inv_if.h` | Supported classic CAN bitrates | `can_inv_bitrate_t`: 125k, 250k, 500k (default), 1000k bps (16 tq from 80 MHz PLL2Q), changeable only while LV is off | Matches arch v1.5 sec 14 exact integer division from 80 MHz PLL2Q and safe LV-off reconfiguration rule (KC-08). |
| CD-06 | `eth_if.h` | `eth_if_publish_telemetry()` in v1 | Present in header with `ETH_IF_MAX_PAYLOAD = 1472u`; returns `ETH_IF_ERR_PARAM` on invalid args and `ETH_IF_ERR_UNSUPPORTED` otherwise in v1 | Preserves API stability while honoring arch v1.5 sec 8 (link bring-up only), D7 (no Ethernet control), and KC-09. |
| CD-07 | `service_port_if.h` | D6 service-port session timeout default | `SERVICE_PORT_SESSION_TIMEOUT_MS = 30000u` (30 s, UNVERIFIED, build/init configurable; `0` rejected as `SERVICE_PORT_ERR_PARAM`) | Architecture v1.5 D6 mandates a 30 s default session timeout triggering Disable + LV cut (KC-09). |
| CD-08 | `service_port_if.h` | Command table capacity, line, and token limits | `MAX_CMDS = 24`, `MAX_LINE_BYTES = 128`, `MAX_ARGS = 8`, `SVC_TOKEN_MAX_LEN = 32` | Covers all arch v1.5 sec 15 commands with bounded static RAM and matches 32-byte `unlock_token_hash` input (KC-09). |
| CD-09 | `supervision_if.h` | `safety_ctrl` liveness observation | WP7 polls WP2's `safety_ctrl_sequence()` (WP2 ED-25), while `can_inv` uses bound `supervision_checkin_safety()` and QM tasks use `supervision_checkin_qm()` (see CD-13) | Keeps frozen WP2 untouched while enforcing strict safety/QM caller isolation (KC-06). |
| CD-10 | `supervision_if.h` | Static log entry size | `SUPERVISION_LOG_MAX_MSG_BYTES = 96` bytes per entry; internal RAM struct only (not wire-serialized, KC-10) | Bounded stack/RAM footprint; secrets and unlock tokens are explicitly forbidden from logging. |
| CD-11 | `telemetry_if.h` | Safety summary decoupling | Mirror key `safety_status_t` fields in `telemetry_safety_summary_t` with `TELEMETRY_SAFETY_STATE_*` constants verified by C11 `_Static_assert` against `safety_ctrl.h` (KC-10) | Keeps `contracts/include/` self-contained while guaranteeing compile-time enum lockstep when WP2 is included. |
| CD-12 | `osal.h` | Critical sections privileged-only (KC-01) | `osal_critical_enter/exit` removed from public `osal.h`. Unprivileged tasks use OSAL mutex/queue/sem or lock-free seqlocks/atomics. WP1 owns privileged BSP critical sections and MUST fault (MemManage/HardFault) if reached unprivileged. | On ARMv7-M (Cortex-M7) under FreeRTOS-MPU, unprivileged `MSR BASEPRI` is silently ignored, giving false exclusion. |
| CD-13 | `supervision_if.h` | Split check-in & single canonical verdict type (KC-06, AC-W1-01) | Pre-scheduler `supervision_register_safety_task()` issues one `supervision_handle_t` per safety task bound to task ID + `osal_task_handle_t`; `supervision_checkin_qm()` accepts QM IDs only. `supervision_verdict_t` is the single canonical verdict type queued by WP1 `bsp_verdict_q` with `SUPERVISION_PASS_ENC_TRUE (0xA5A55A5Au)` / `SUPERVISION_PASS_ENC_FALSE (0x3C3CC3C3u)`; drain-all, non-canonical = fail, > 150 ms = fail. | Prevents QM spoofing of `can_inv` check-ins, removes duplicate verdict structs, and eliminates plain-bool verdict crossing across safety boundaries. |
| CD-14 | `osal.h`, `can_inv_if.h` | Bounded waits in safety tasks & EEPROM timeout cap (KC-04) | `OSAL_WAIT_FOREVER` is forbidden in `safety_ctrl`, `can_inv`, and `monitor`. `CAN_INV_EEPROM_MAX_TIMEOUT_MS = 100u` (Lead design choice, no datasheet claim); `eeprom_get` returns `CAN_INV_ERR_PARAM` above 100 ms or at 0. | Prevents indefinite blocking in safety-related tasks and bounds service-port CAN wait latency. |
| CD-15 | `vbat_telemetry_if.h` | Self-enforced LV-off guard on VBAT calibration (KC-02) | Both `vbat_telemetry_set_cal()` and `vbat_telemetry_compute_cal()` query `safety_ctrl_get_state()` inside WP3 and return `VBAT_TEL_ERR_LV_NOT_OFF` unless state is `SAFETY_STATE_SAFE_OFF`, `SAFETY_STATE_STANDBY_LV_OFF`, or `SAFETY_STATE_FAULT_OFF`. | Prevents QM `service` task from mutating active safety VBAT gain while LV is energized (arch v1.5 D11). |

## Lead approval
Contracts v1.2 (CD-01..CD-15, resolving KC-01..KC-13, AC-09, and AC-W1-01 against architecture v1.5) are FROZEN; changes only through the firmware lead.
