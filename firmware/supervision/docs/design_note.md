# KDI-1 WP7 Supervision — Design Note (Rev 3, Phase B Final)

## 1. Scope & Contract Baseline
- **Product / Board:** Kestrel Drive Interface (`KDI-1`), supervising the 48 V motor inverter interface.
- **Frozen Contracts:** Contracts v1.2 (`ask-dsi6ja`, 13/13 files verified in `contracts/CONTRACTS_VERSION.txt`). Implements `supervision_if.h` and `telemetry_if.h`.
- **Upstream Headers:**
  - `contracts/upstream/bsp_config.h` (matches WP1).
  - `contracts/upstream/safety_ctrl.h`: **WP7-05 CLOSED** — synced to WP2.2 (`a8323360e13bb54c3ff989d51a14a26c50c82fd1ef6fa52d71ad2c8fa483dd5f`, read-only).
- **KC-19 (Lead ruling (a)):** WP7 supervises `safety_ctrl` on **BOTH** `safety_ctrl_sequence()` advancing every 100 ms cycle **AND** its `supervision_checkin_safety()` deadline (100 ms, sequence advancing every cycle). Either failing alone or both failing produces `SUPERVISION_PASS_ENC_FALSE` with `SUPERVISION_MASK_SAFETY_CTRL`. The comment in `supervision_if.h:101, 200-201` will be corrected in Contracts v1.3 as `KC-19`; v1.2 remains frozen.

## 2. Safety Architecture & Review Closures (WP7-01..WP7-13, AC-W7-01..03)

### 2.1 Sticky FAIL Latch & Verdict Queue Policy (WP7-01 / AC-W7-03)
- `s_fail_latched` and `s_latched_fail_mask` are `RAM_SM_3`-protected (`val` + `~val`).
- Once any evaluation cycle fails (or any `RAM_SM_3` check fails), `s_fail_latched` latches `true` permanently until reset, so every subsequent verdict published to `s_verdict_snap` and `bsp_verdict_q` is `SUPERVISION_PASS_ENC_FALSE` with the accumulated `failed_safety_mask`.
- **WP1 expectation:** WP1 Phase 2 `bsp_verdict_q_push()` additionally overwrites a queued `PASS` slot on `FAIL` when full so no `FAIL` is delayed. Even if a queue-full drop occurs, WP7's sticky latch ensures every subsequent cycle re-emits `FAIL`.

### 2.2 Pre-Scheduler Init & Registration Sealing (WP7-02 / WP7-07)
- `supervision_init()` refuses calls when `osal_scheduler_started()` is true OR when `s_init_sealed == SUPERVISION_PASS_ENC_TRUE`, returning `SUPERVISION_ERR_UNAUTHORIZED` without mutating any state.
- `supervision_register_safety_task()` and `supervision_bind_monitor_handle()` reject calls after `osal_scheduler_started()` (including unbound slots, killing mutation `M8`) and reject duplicate binds.

### 2.3 Privilege Separation, MPU Sections & SVC Gateway (WP7-03 / WP7-09 / WP7-13)
- **Unprivileged tasks never write supervision state directly.**
- `supervision_checkin_safety()` and `supervision_checkin_qm()` retain their exact frozen v1.2 signatures and trap via `s_svc_ops` (WP1 SVCall gateway on target; fake SVC trampoline on host) into privileged handlers:
  - `supervision_svc_checkin_safety_handler(handle, seq, now_ms, caller, in_isr)`
  - `supervision_svc_checkin_qm_handler(task_id, seq, now_ms, in_isr)`
  - `supervision_svc_read_priv_snapshot_handler(out)` (read-only snapshot of `.kdi1_supervision_priv` for unprivileged `supervision_step()` and `supervision_get_spoof_count()`; under `SUPERVISION_TARGET_STM32H7`, `read_priv_snapshot == NULL` fails closed to `SUPERVISION_MASK_MONITOR` + `FAIL` latch / `UINT32_MAX` spoof count with zero direct branch to the privileged handler)
  - **WP1 Integration Requirement (WP7-F2-06):** WP1's privileged SVCall dispatcher MUST validate that the caller-supplied `out` pointer (`[out, out + sizeof(supervision_priv_snapshot_t))`) lies entirely within the unprivileged caller's writable RAM (`.monitor_data` or monitor task stack, never `.kdi1_supervision_priv` or privileged/peripheral address space) before invoking `supervision_svc_read_priv_snapshot_handler(out)`.
- **Linker Sections (WP1 MPU Expectation):**
  - `.kdi1_supervision_priv` (`KDI1_SUPERVISION_PRIV_DATA`): holds `s_safety_bindings[]`, `s_safety_slots[]`, `s_qm_slots[]`, `s_spoof_count`, `s_init_sealed`, `s_monitor_handle_bound`, `s_monitor_handle`. WP1 MPU configures this region as **privileged-RW / unprivileged-NO-ACCESS** (and seals bindings RO after scheduler start).
  - `.monitor_data` (`KDI1_SUPERVISION_MON_DATA`, `0x20006000`, 1 KB, matching WP1 `linker/stm32h723vg.ld`): holds `s_verdict_snap` and `RAM_SM_3` monitor state, separate from WP2 `.safety_snapshot`. WP1 MPU grants `monitor` RW and unprivileged readers RO access to `s_verdict_snap`.
- **ISR Rejection & Saturating Spoof Counter:** Both privileged handlers reject Handler-mode (`in_isr == true`, read via `mrs %0, ipsr` on Cortex-M7) with `SUPERVISION_ERR_UNAUTHORIZED` and increment `s_spoof_count` with saturation at `UINT32_MAX` exclusively inside privileged context.
- **High-Hamming Slot Tokens & RAM_SM_3 Bindings (WP7-13):**
  - `SVC_TOKEN_SC = 0x5C3A96C5u`, `SVC_TOKEN_CAN = 0xA3C5693Au` (HD=32 vs SC), `SVC_TOKEN_MON = 0x965AC3A5u` (HD=12 vs SC, HD=20 vs CAN).
  - Each binding stores `RAM_SM_3`-protected `bound_sm3` and `token_sm3` plus redundant `owner_task` / `owner_task_dup` handles.

### 2.4 Verdict Freshness & Every-Cycle Sequence Advancement (WP7-04 / WP7-09 / WP7-12)
- `supervision_verdict_is_fresh()` matches WP2 `watchdog_gate.c`: requires `verdict != NULL`, `pass_enc == SUPERVISION_PASS_ENC_TRUE`, `failed_safety_mask == SUPERVISION_MASK_NONE`, and `(uint32_t)(now_ms - verdict->timestamp_ms) <= 150u`.
- All three safety slots (`SAFETY_CTRL`, `CAN_INV`, `MONITOR`) are checked every 100 ms `supervision_step()`.
- Both `safety_ctrl_sequence()` and safety task check-in `seq` values MUST advance every 100 ms cycle (halving worst-case detection latency from 200 ms to `<= 100 ms`).

### 2.5 Seqlock Barriers & QM Reader Priority Note (WP7-10)
- All seqlock writers and readers issue `svc_sm3_dmb()` (`__asm__ volatile ("dmb" ::: "memory")` on Cortex-M7) around payload access.
- Because `monitor` (prio 4) has higher priority than QM tasks (`eth_net` prio 3, `service` prio 2), if `monitor` preempts a QM check-in mid-write (odd `gen`), all 4 bounded seqlock retries immediately fail without blocking or livelock; QM tasks use a 1000 ms deadline (10 monitor cycles), so a single torn cycle is harmless and never affects the safety verdict.

### 2.6 LED State Machine, Synchronized Logger & Reset Reason (WP7-08 / WP7-11 / AC-W7-02)
- `src/svc_led.c` marks `pattern` and `pulse_pending` `volatile` for cross-task `can_inv` (prio 5) -> `monitor` (prio 4) visibility, implementing deterministic 100 ms `OFF`, `ON`, `SLOW_BLINK` (1 Hz), `FAST_BLINK` (5 Hz), and single-shot `PULSE`.
- `src/svc_log.c` protects the 32-entry static ring buffer with a static OSAL mutex using bounded timeout `SUPERVISION_LOG_MUTEX_TIMEOUT_MS = 5u` (never `OSAL_WAIT_FOREVER`) and logs the boot `reset_reason_mask` on init.
- `supervision_bsp_ops_t.get_reset_reason` adopts WP1's authoritative `bsp_reset_reason_t bsp_reset_reason_get(void)` return-by-value signature via `supervision_reset_reason_t` and `supervision_reset_reason_to_mask()`.

### 2.7 Clock Plausibility & IWDG1 LSI Tolerance (AC-W7-01)
- **IWDG1 Timeout Derivation:** Per architecture v1.5 §10.3 & §13 citing **DS13313 Rev 5 Table 38 (p. 117)**, `fLSI = 29.4–33.6 kHz` over `-40..125 °C`. With prescaler `/32` (`IWDG_PR = 011`, RM0468 §50) and `RL = 199` (6400 LSI cycles):
  - Minimum timeout (33.6 kHz): `6400 / 33600 = 190.5 ms`
  - Nominal timeout (32.0 kHz): `6400 / 32000 = 200.0 ms`
  - Maximum timeout (29.4 kHz): `6400 / 29400 = 217.7 ms`
  - Candidate closed window (`WIN = 174`, 25 ticks): `23.8–27.2 ms` (well below 50 ms refresh period).
- **Gross SYSCLK-vs-LSI Plausibility Hook:** `supervision_clk_ops_t.check_sysclk_vs_lsi` is invoked inside `svc_eval_monitor()` every 100 ms; returning `false` sets `SUPERVISION_MASK_MONITOR` and latches `FAIL`.
- **UNVERIFIED:** Exact RM0468 timer input-capture register path/page for internal LSI cross-measurement is **UNVERIFIED** (RM0468 PDF not present on host box; no register addresses invented).

## 3. Open Bring-Up / UNVERIFIED Items
1. **WP7-05 (CLOSED):** `contracts/upstream/safety_ctrl.h` synced to WP2.2 (`a8323360e13bb54c3ff989d51a14a26c50c82fd1ef6fa52d71ad2c8fa483dd5f`, read-only).
2. **AC-W7-01:** RM0468 timer input-capture path/registers for internal LSI cross-measurement (hook implemented; hardware driver & RM0468 page citation pending).
3. **Stack HWM & Task Creator (WP7-F-08):** At system integration, WP1 `app_init.c` is the single creator of the `monitor` task (reconciling `SUPERVISION_MONITOR_STACK_WORDS = 384u` vs WP1's 512-word provisional budget); `supervision_start_task()` is retained as WP7's standalone/test entry point. Stack HWM to be confirmed `>= 25%` margin on target.
4. **QM Deadline:** `SUPERVISION_QM_DEADLINE_MS = 1000u` to be validated under real Ethernet + USB CDC load.
5. **LED Polarity / Pin Mapping:** PE5 (`LED_HEARTBEAT`) and PE6 (`LED_CAN_ACT`) active-high polarity to be verified against rev D/E hardware schematic at bring-up.
6. **Target Execution:** Real STM32H723 hardware execution (MPU regions, SVCall dispatch, IWDG1 window timing, CSS NMI).
