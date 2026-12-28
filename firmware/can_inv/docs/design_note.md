# KDI-1 WP4 CAN: design note (Rev 2, Phase B)

Baseline: architecture v1.5, contracts v1.2 (frozen, Lead ask-dsi6ja; v1.2 is additive on v1.1), WP4 brief, pinmap.md sections 1 and 3.8, inverter-interface-facts.md section 1.

## 1. Scope of this revision

Phase A: bit-timing calculator, protocol codec, bus-silent policy, `inverter_if` implementation, the contract API skeleton, host tests and the gate. The target register driver, the RX queue from the FDCAN ISR, bus-off recovery, the periodic command cadence and stale-upstream handling are Phase B. Where the skeleton does not yet do something, the code says so (`drv_fdcan` is a host model in Phase A).

## 2. Modules

| Module | Role |
|---|---|
| `can_inv_bit_timing` | 16 tq table for 125/250/500/1000 kbit/s on the 80 MHz PLL2Q kernel clock; bitrate and sample-point calculators used by the host tests. |
| `can_inv_codec` | Decode 0x016 (state, fault bits, millis since last command), classify 0x01C/0x01D; encode 0x019 Disable (0x00) and Clear Faults (0xFF, FAULTED only) and 0x01B EEPROM Get (ReadyToSwitch only). TX guard rejects everything else, including 0x01A and motion commands (D5, CD-04). |
| `can_inv_bus_silent` | Policy: monitoring = not configured; transceiver normal = LV active; TX allowed = configured and LV active and not bus-off. |
| `drv_fdcan` | Phase A host model of the TX path with the codec guard; counts frames per ID so tests can prove 0x01A is never queued. |
| `can_inv_core` | Implements `can_inv_if.h`; polls `safety_ctrl_get_state()` every cycle and drives PD2 through `bsp_pd2_set_standby()`. |
| `can_inv_task` | 10 ms loop, priority 5, 768-word stack (static asserts against the OSAL constants). |
| `inverter_if_impl` | WP2 hook. `inverter_if_is_disabled_state()` is false while telemetry is absent (WP2-ED-10). |

## 3. Bit timing (80 MHz kernel clock, 16 tq)

NTSEG1 = 12 (segment 1 = 13 tq), NTSEG2 = 1 (segment 2 = 2 tq), NSJW = 0 (SJW = 1). Sample point (1 + 13) / 16 = 87.5 %. NBTP layout: RM0468 Rev 3 section 61.5.7 (NSJW 31:25, NBRP 24:16, NTSEG1 15:8, NTSEG2 6:0). NBTP is writable only while CCCR.INIT and CCCR.CCE are set.

| Bitrate | NBRP | NBTP |
|---|---|---|
| 125 kbit/s | 39 | 0x00270C01 |
| 250 kbit/s | 19 | 0x00130C01 |
| 500 kbit/s (default, architecture v1.5 section 14) | 9 | 0x00090C01 |
| 1000 kbit/s | 4 | 0x00040C01 |

Kernel clock: FDCANSEL = 0b10 selects pll2_q_ck at 80 MHz (WP1 bsp_clock).

CAN CCU: CCFG.BCC (bit 6) bypasses calibration. The CCFG reset value 0x00000004 has BCC = 0, so WP4 must set BCC = 1 before the tq clock is valid; WP1 does not touch the CCU. The RM text calls bypass the "default configuration", which conflicts with the reset value. Target programming is Phase B.

## 4. Bus-silent start and PD2

- Not configured (flash config CRC missing or invalid): CCCR.MON = 1 (bus monitoring, RM0468 Rev 3 section 61.4), not ASM (restricted operation still acknowledges). PD2 stays high (standby).
- LV state comes only from polling `safety_ctrl_get_state()` (contracts v1.1 KC-03; `can_inv_set_lv_active` removed). PD2 low (normal) in LV_ENABLING, LV_ON, SHUTDOWN; PD2 high (standby) in SAFE_OFF, STANDBY_LV_OFF, FAULT_OFF. An invalid state counts as inactive. TCAN1044-Q1 SLLSF17D section 8.4.3: STB high = standby.
- PD2 is written only through WP1 `bsp_pd2_set_standby()`; WP4 never touches GPIOD. Readback, if needed, is `bsp_pd2_is_standby()` (SVC BSP_SVC_ID_PD2_CAN_STB_GET).

## 5. Contracts v1.2 adaptation

- `can_inv_set_lv_active` is gone; the v1.0 remnant was deleted.
- `can_inv_bus_cfg_t.bitrate_bps` is `can_inv_bitrate_t`.
- `can_inv_set_bus_config()` requires the caller's `lv_is_off` and also cross-checks the polled state (contract comment): accepted only when the polled state is SAFE_OFF, STANDBY_LV_OFF or FAULT_OFF.
- EEPROM_SET ID macros were dropped. 0x01A and 0x01C are local constants (`CAN_INV_ID_EEPROM_SET_LOCAL`, `CAN_INV_ID_EEPROM_SET_RSP_LOCAL`), cited to INV-DOC-1.
- `can_inv_eeprom_set()` always returns CAN_INV_ERR_UNSUPPORTED and never transmits 0x01A (CD-04); tested.
- `can_inv_eeprom_get()` returns CAN_INV_ERR_PARAM for timeout 0 or above CAN_INV_EEPROM_MAX_TIMEOUT_MS (100u); tested at 100 and 101. The Phase A skeleton returns UNSUPPORTED for a valid request; the exchange is Phase B.
- No OSAL_WAIT_FOREVER and no osal_critical_* (KC-01, KC-04).
- Supervision: check-in uses `supervision_checkin_safety(handle, seq, now_ms)`. The handle is issued by privileged pre-scheduler init via `supervision_register_safety_task(SUPERVISION_SAFETY_TASK_CAN_INV, owner_task, &handle)`. WP4 cannot register itself (unprivileged, and registration is sealed after scheduler start), so integration passes the handle in through `can_inv_bind_supervision_handle()`, accepted once. Until bound, or if WP7 rejects the check-in, the cycle counts a check-in failure and nothing is reported, so the monitor sees a missed deadline.

## 6. Contract issues (closed against contracts v1.2)

| ID | Issue | Resolution |
|---|---|---|
| KC-01 | osal_critical_enter/exit exposed to unprivileged tasks | Closed: removed from public osal.h in v1.1. WP4 uses no critical section. |
| KC-03 | can_inv_set_lv_active callback vs polling | Closed: removed in v1.1. WP4 polls safety_ctrl_get_state(). |
| KC-04 | OSAL_WAIT_FOREVER and unbounded EEPROM timeout | Closed: forbidden in safety tasks; CAN_INV_EEPROM_MAX_TIMEOUT_MS = 100u; above it returns PARAM. |
| KC-06 | supervision check-in API | Closed: registered handle API in v1.1, caller check in v1.2. WP4 binds the handle (section 5). |
| KC-08 | bitrate type and EEPROM_SET IDs | Closed: can_inv_bitrate_t; IDs dropped, local constants used. |

## 7. Open questions for the Lead

1. Who calls `can_inv_bind_supervision_handle()`? Proposal: privileged pre-scheduler init, after it creates the can_inv task and registers SUPERVISION_SAFETY_TASK_CAN_INV. If the Lead prefers another hand-off, the bind function is the only WP4 change.
2. The CCU BCC reset-value conflict (section 3) needs confirmation on hardware; Phase B will set BCC = 1 regardless.

## 8. UNVERIFIED

| Item | Why |
|---|---|
| DLC of 0x016, 0x01C, 0x01D | Not stated in inverter-interface-facts.md. Decoder requires DLC >= 8 for 0x016. 0x01D is accepted only at DLC 8, the length of the 0x01B request; any other DLC is malformed. The expected 0x01D DLC is UNVERIFIED. |
| Payload layout of 0x01C / 0x01D | Not stated; frames are classified only. |
| 0x016 telemetry period and freshness window | Not published. Window set to the contract default timeout of 1000 ms. |
| T_cmd default 100 ms | Marked UNVERIFIED in can_inv_if.h. |
| PD0/PD1/PD2 against the schematic | Taken from pinmap.md only. |
| CCU BCC behaviour | RM text vs reset value conflict. |
| All target hardware behaviour | Never run on hardware; drv_fdcan is a host model in Phase A. |

## 9. Phase B implementation

- Hardware layer: `fdcan_hw_read32/write32` (`include/fdcan_hw.h`). Target: `src/fdcan_hw_stm32.c` (volatile 32-bit access). Host: `src/stubs/fdcan_hw_host.c` register and message RAM model.
- `drv_fdcan.c`: FDCAN1 register driver. Enables RCC_APB1HENR.FDCANEN (bit 8), enters INIT, sets CCE, sets CCU CCFG.BCC = 1 and CDIV = 0 (DEV-405), writes NBTP, GFC (standard frames to Rx FIFO 0, extended and remote rejected), Rx FIFO 0 of 16 elements in blocking mode, Tx FIFO only with 4 elements (ES0491 Rev 9 2.22.2), MON when unconfigured, ASM and FDOE clear, RF0N on interrupt line 0 and BO on line 1, NVIC enable for FDCAN1_IT0 (19) and IT1 (21). Register citations: RM0468 Rev 3 section 61.5.
- RX path: FDCAN1_IT0 moves FIFO frames into a static OSAL queue of depth 16 (`osal_queue_send_from_isr`). can_inv drains up to 16 items per cycle with timeout 0. No OSAL_WAIT_FOREVER.
- Bus-off: see section 11.
- Stale upstream (D6): after an upstream refresh has been seen, if none arrives for CAN_INV_UPSTREAM_STALE_MS (1000 ms, the contract default timeout, UNVERIFIED), can_inv calls `safety_ctrl_request(SAFETY_REQ_DISABLE, SAFETY_SRC_INTERNAL)` once and sends Disable (0x019, 0x00), repeated every T_cmd (100 ms) while stale. v1 does not otherwise repeat a command stream (architecture v1.5 section 14, D5).
- EEPROM get: service posts field and sequence and waits in 1 ms steps bounded by timeout_ms (1..100). can_inv sends 0x01B only when ReadyToSwitch and TX is allowed. A 0x01D completes the request, but its payload layout is not in inverter-interface-facts.md, so the call returns CAN_INV_ERR_UNSUPPORTED and does not write out_value (UNVERIFIED). A state change away from ReadyToSwitch returns WRONG_STATE.
- Periodic command cadence: in v1 the only periodic transmission is the stale-upstream Disable above.

## 10. Concurrency (Review WP4-02, Lead rulings)

- Only the can_inv task writes `s_core` and calls `drv_fdcan_init()` after init.
- `can_inv_set_bus_config()` (service) validates, checks LV-off, and queues the bitrate in a single request slot. It returns CAN_INV_OK when accepted, or CAN_INV_ERR_QUEUE_FULL while a previous request is not retired. The can_inv cycle applies it and re-checks `safety_ctrl_get_state()` for LV-off immediately before `drv_fdcan_init()`. If LV is no longer off, the request is dropped and the slot is retired. OK therefore means accepted, not applied; the applied bitrate is visible in the snapshot.
- Snapshot: double buffer plus seqlock. Writer increments the generation to odd, DMB, writes the inactive slot, DMB, switches the active index, DMB, increments to even. Reader reads the generation, DMB, copies, DMB, reads again, and retries while the values differ or the generation is odd.
- Every service-facing API reads only the published snapshot: `can_inv_request_disable`, `can_inv_request_clear_faults`, `can_inv_eeprom_get` (including the published bus-off flag), and `can_inv_get_snapshot`. Consequence: a state or bus-off change is visible to service after the next can_inv cycle (10 ms slot).
- Disable and clear request flags are volatile and consumed with `__atomic_exchange_n` (DEV-407).
- Supervision bind: once only, before the scheduler starts. Distinct results: CAN_INV_BIND_ERR_NULL, CAN_INV_BIND_ERR_INVALID (slot_token 0), CAN_INV_BIND_ERR_SCHEDULER_STARTED, CAN_INV_BIND_ERR_ALREADY_BOUND. Unbound or rejected check-in means no check-in (fail safe). Caller: WP1 `platform/src/app_init.c`.

## 11. RX overflow and bus-off policy (Review WP4-06)

- Rx FIFO 0 is in blocking mode (RXF0C.F0OM = 0). RM0468 Rev 3 section 61.4.4 "Rx FIFO blocking mode": when the FIFO is full, a newly received message is discarded and the message lost condition is signalled by RXF0S.RF0L. So the hardware drops the newest frame.
- The ISR moves at most 16 frames per interrupt into the queue. If the queue is full, `osal_queue_send_from_isr` fails, the frame is dropped (newest dropped) and `s_rx_q_drops` increments. The counter is published nowhere in the contract snapshot; it is readable through `can_inv_rx_queue_drops()`.
- RF0L is not enabled as an interrupt and not counted in software. Open point.
- Bus-off: on Bus_Off the hardware sets CCCR.INIT (RM0468 Rev 3 section 61.5.13). can_inv counts the entry and clears INIT to start recovery. The device then waits for 129 occurrences of bus idle (129 x 11 recessive bits) before it rejoins. There is no additional software backoff: recovery is restarted only if Bus_Off is still set and INIT is set again. TX stays blocked while PSR.BO = 1. No backoff limit is specified by the architecture; a repeated bus-off therefore retries at the hardware recovery rate.

## 12. Disabled-state and Clear Faults rulings (AC-W4-01)

- `inverter_if_is_disabled_state()` is true only for ReadyToSwitch with fresh telemetry. Init and Faulted are "not confirmed disabled". SHUTDOWN does not treat them as disabled and takes its bounded path to LV off, which is fail-safe.
- Clear Faults (0x019, 0xFF) is never sent automatically, only on an explicit service command (`inv cmd clear`). The request is accepted only in LV_ON with fresh telemetry reporting Faulted. The cycle re-checks LV_ON, freshness and Faulted before TX and drops the request otherwise. It is never sent from FAULT_OFF (PD2 standby, no TX). Sending it in LV_ON is acceptable because it commands no motion (D5). Recovery after a fault is an operator fault clear (WP2 policy), then an unlocked re-enable.

## 13. Phase B UNVERIFIED and open points

- 0x01D payload layout.
- 0x01D DLC: accepted only at DLC 8, the length of the 0x01B request. This is the safest documented assumption; the expected 0x01D DLC is not stated in inverter-interface-facts.md. UNVERIFIED, bring-up check.
- IR flag clear by writing 1: DEV-406 closed. RM0468 Rev 3 section 61.5.15 p.2578: a flag is cleared by writing a 1 to the corresponding bit position; writing a 0 has no effect.
- INIT read-back poll limit 100000.
- WP1 MPU: the can_inv task regions are exactly FDCAN1 registers 0x4000A000-0x4000A3FF (1 KB) and TX FIFO RAM 0x4000AD00-0x4000AD3F (64 B). RX FIFO RAM 0x4000AC00-0x4000ACFF, the rest of the message RAM, and the CAN CCU at 0x4000A800-0x4000ABFF are privileged-only. RX FIFO access is ISR-only (src/drv_fdcan.c:375-402). FDCAN2 (0x4000A400-0x4000A7FF) and FDCAN3 are also outside the task regions. RM0468 Rev 3 Table 7 p.138 lists these boundaries (the rows are on printed page 138; page 137 is the previous continuation of Table 7 and does not contain them). WP4 does not edit WP1.

Task-context FDCAN access list, evidence that the two task regions cover every access reachable from the can_inv task. The task entry calls only can_inv_cycle (src/can_inv_task.c:21). Bases: FDCAN1 0x4000A000, message RAM 0x4000AC00.

| Function | file:line | Access | Offset | Address |
|---|---|---|---|---|
| wait_init (from reconfigure) | src/drv_fdcan.c:86 | R CCCR | 0x018 | 0x4000A018 |
| enter_init (from reconfigure) | src/drv_fdcan.c:95 | R CCCR | 0x018 | 0x4000A018 |
| enter_init | src/drv_fdcan.c:97 | W CCCR.INIT | 0x018 | 0x4000A018 |
| latch_hw_fault (reconfigure timeout) | src/drv_fdcan.c:112 | R CCCR | 0x018 | 0x4000A018 |
| latch_hw_fault | src/drv_fdcan.c:113 | W CCCR.INIT | 0x018 | 0x4000A018 |
| drv_fdcan_reconfigure | src/drv_fdcan.c:213-214 | R/W CCCR.CCE | 0x018 | 0x4000A018 |
| drv_fdcan_reconfigure | src/drv_fdcan.c:215 | W NBTP | 0x01C | 0x4000A01C |
| drv_fdcan_reconfigure | src/drv_fdcan.c:217 | R CCCR | 0x018 | 0x4000A018 |
| drv_fdcan_reconfigure | src/drv_fdcan.c:223 | W CCCR.MON | 0x018 | 0x4000A018 |
| drv_fdcan_reconfigure | src/drv_fdcan.c:225-226 | R/W CCCR.INIT clear | 0x018 | 0x4000A018 |
| drv_fdcan_monitoring_mode | src/drv_fdcan.c:285 | R CCCR.MON | 0x018 | 0x4000A018 |
| drv_fdcan_bus_off | src/drv_fdcan.c:290 | R PSR.BO | 0x044 | 0x4000A044 |
| drv_fdcan_init_mode | src/drv_fdcan.c:295 | R CCCR.INIT | 0x018 | 0x4000A018 |
| drv_fdcan_start_bus_off_recovery | src/drv_fdcan.c:301-302 | R/W CCCR.INIT clear | 0x018 | 0x4000A018 |
| drv_fdcan_tec | src/drv_fdcan.c:308 | R ECR | 0x040 | 0x4000A040 |
| drv_fdcan_rec | src/drv_fdcan.c:313 | R ECR | 0x040 | 0x4000A040 |
| drv_fdcan_send | src/drv_fdcan.c:327 | R CCCR and PSR | 0x018, 0x044 | 0x4000A018, 0x4000A044 |
| drv_fdcan_send | src/drv_fdcan.c:331 | R TXFQS | 0x0C4 | 0x4000A0C4 |
| drv_fdcan_send | src/drv_fdcan.c:344-347 | W Tx FIFO element | message RAM | 0x4000AD00-0x4000AD3F |
| drv_fdcan_send | src/drv_fdcan.c:348 | W TXBAR | 0x0D0 | 0x4000A0D0 |

TX FIFO RAM: Tx FIFO starts at word 64, byte offset 0x100 from 0x4000AC00, so 0x4000AD00. Four elements of 16 bytes span 0x4000AD00-0x4000AD3F (64 B), which is the task TX region.

No task-context access to the CCU, FDCAN2, RCC or NVIC. latch_hw_fault calls bsp_fdcan_shutdown() (src/drv_fdcan.c:114), a WP1 privileged hook, and does not write NVIC or RCC itself.

Not task context, listed so the ISR path is not missed: drv_fdcan_rx_pop from can_inv_rx_isr reads RXF0S (src/drv_fdcan.c:375, 0x4000A0A4), reads Rx FIFO 0 message RAM 0x4000AC00-0x4000ACFF (src/drv_fdcan.c:380-383) and writes RXF0A (src/drv_fdcan.c:402, 0x4000A0A8). drv_fdcan_rx_isr_clear writes IR (src/drv_fdcan.c:412, 0x4000A050). drv_fdcan_err_isr writes IR (src/drv_fdcan.c:417, 0x4000A050). The task drains the queue, not the FIFO.

can_inv_init is the single owner of drv_fdcan_hw_init and the fault latch (Lead option A). It is called once by WP1 app_init_run, privileged, pre-scheduler. drv_fdcan_hw_init (src/can_inv_core.c:309) touches RCC_APB1HENR 0x580244EC, NVIC ISER0 0xE000E100 and CCU CCFG 0x4000A804. The can_inv task does not call can_inv_init.
- FDCAN clock enable and NVIC enable are done by `drv_fdcan_hw_init`, privileged and pre-scheduler.
- Target hardware behaviour.
