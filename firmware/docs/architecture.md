# Kestrel Drive Interface (KDI-1): firmware architecture (v1.5, ASIL D architecture, not achieved)

Status: baseline. FreeRTOS at 400 MHz on VOS1 and the ISO 26262 ASIL D target are approved by Osama. All remaining architecture decisions are made by the firmware lead and recorded in section 23 (Osama delegated them on 2026-12-28).
Target: STM32H723VGT6 on the rev C interface board, with rev D changes (OV_FAULT_MCU on PD5, LV_OUT_SENSE on PA6, per the hardware lead; still to be checked against the rev D schematic). Inputs are pinmap.md and inverter-interface-facts.md in this folder.
Citation keys: DS13313 = STM32H723 datasheet Rev 5; RM0468 Rev 3; ES0491 Rev 9; AN4838 Rev 11; AN4839 Rev 2; AN5342 Rev 9 (ECC management); UM2331 Rev 9 (STM32H7 single-core safety manual); SNLS654D = DP83TC812 Rev D (July 2026); SLLSF17D = TCAN1044-Q1; INV-DOC-1 = inverter documentation, Release 1.5; INV-DOC-2 = inverter datasheet, Revision 3; HW-LEAD = Lead Hardware Design Engineer answers on rev C. Vendor inverter documents are cited by generic IDs [INV-DOC-n].
Anything not confirmed by a source is marked **UNVERIFIED**. Numbers I computed myself are marked **derivation**.

## Changelog
| Rev | Date | Change |
|---|---|---|
| v1.0 | 2026-12-28 | KDI-1 architecture v1.0 (consolidates internal drafts v1-v5). FreeRTOS at 400 MHz / VOS1 approved; ISO 26262 ASIL D target. Safety concept, freedom from interference, supervision, VBAT limits and diagnostics, IWDG window and boot handoff, CAN default and silent start, and the lead decisions from the WP2 design reviews are included. Product and inverter references are generic. |
| v1.1 | 2026-12-28 | Section 23: architecture decisions D1-D10 made by the firmware lead (decomposition target, RTOS wrapper, own self-tests, FTTI 500 ms target, CAN supervisory role, loss-of-source reaction, service-port-only enable with unlock, no v1 bootloader, inverter fault cuts feed, repo layout). Rev D pins PD5 (OV_FAULT_MCU) and PA6 (LV_OUT_SENSE) from the hardware lead. |
| v1.2 | 2026-12-28 | D1: rev D is QM, claim "ASIL D architecture, not achieved"; ext_wdg_if moved to REV_E. VBAT runtime cut lowered from 45.5 V to 44.0 V against the confirmed OV trip worst case (45.2-48.1 V). |
| v1.3 | 2026-12-28 | D11: hardware OV comparator is the primary overvoltage barrier; the software 44.0 V cut is a secondary layer and is not required to act first (review WP2-AC-07). Corrected the divider tolerance statement. Removed stale "pins not assigned" and "provisional" prose (WP2-AC-08). |
| v1.4 | 2026-12-28 | Hardware lead full OV worst case including TL431A temperature drift: trip 44.40-49.01 V, release 41.23-45.94 V, minimum hysteresis 2.97 V; lowest trip for plausibility is now 44.4 V (was 45.2 V). Runtime cut stays 44.0 V under D11. Enable additionally requires OV_FAULT_MCU inactive on rev D, because release can be as low as 41.23 V, inside the enable window. |
| v1.5 | 2026-12-28 | Resolved internal doc contradictions: unlock required in v1 per D7 (integration sets require_unlock = true, WP2.2 FR-18 flips SAFETY_REQUIRE_UNLOCK_DEFAULT); §15 service-port commands aligned to D5/D7/CD-03/CD-04 (disable|clear only, unlock, can config, vbat cal, EEPROM get only); §14 notes no host motion command stream repeat in v1; D6 service-port session timeout 30 s (build-time configurable, UNVERIFIED); §11.3 QM deadline 1000 ms (degradation only); §10.1/§12 inv_fault_cuts_feed = true per D9; §10.2/§12/§22.1 Rev D pins PD5/PA6; added §24 Interface contracts (firmware/contracts/, CD-01..CD-11). |

## 1. Role and scope
The board is the vehicle-side host for one inverter. It:
- switches the inverter LV feed, which is off at boot;
- talks to the inverter over CAN (FDCAN1) and, later, 100BASE-T1;
- monitors VBAT;
- offers a USB-C CDC service port and a UART3 console.

The resolver, encoder and RTD signals are passive pass-throughs and never reach the MCU (pinmap.md §2). The Ethernet protocol of the inverter is unpublished, so Ethernet support stops at link bring-up until the inverter vendor supplies the protocol (section 8).

## 2. Clocking
- HSE is the 25 MHz crystal Y1 (pinmap.md §3.1).
- SYSCLK at **400 MHz, VOS1**, approved by Osama. DS13313 Table 12 (p.90) gives fCPU max 400 MHz at VOS1, 520 MHz at VOS0, and 550 MHz only with VOS0 plus CPU_FREQ_BOOST. RM0468 p.140 says TCM ECC is disabled when CPU frequency boost is used. 400 MHz avoids that and is far more than this workload needs.
- USB 48 MHz comes from HSI48, trimmed by CRS against USB SOF (RM0468 §9, p.483; HSI48 text p.324).
- PLL1 divider values for SYSCLK will be computed and checked against RM0468 RCC limits during WP1. They are deliberately not fixed here.
- **FDCAN kernel clock: 80 MHz from PLL2 Q** (decision, section 22.1). RCC_D2CCIP1R FDCANSEL[1:0]: 00 = hse_ck (reset default), 01 = pll1_q_ck, 10 = pll2_q_ck (RM0468 p.393). PLL2 is independent of PLL1, so the CAN clock does not depend on the CPU clock choice. Derivation, checked against the limits: HSE 25 MHz / DIVM2 5 = 5 MHz PLL2 input (wide VCO input range 2-16 MHz, DS13313 Table 41); x DIVN2 64 = 320 MHz VCO (wide VCO range 192-836 MHz, RM0468 DIVN2 description); / DIVQ2 4 = 80 MHz pll2_q_ck (PLL2 P/Q/R output max 400 MHz at VOS1, DS13313 Table 41). DIVN2 is programmed as DIVN2 - 1 and DIVQ2 as divisor - 1 (RM0468 PLL2 divider descriptions). WP1 owns the final register writes.

## 3. RTOS: FreeRTOS kernel (V11.3.3 is the current upstream tag)
| Task | Prio | Stack (words, estimate) | Period / trigger | Responsibility |
|---|---:|---:|---|---|
| safety_ctrl | 6 (highest) | 512 | 1 ms tick, plus event flags | LV-feed state machine, VBAT limits, fault handling, only writer of PD3, only refresher of the IWDG. Safety-related. |
| can_inv | 5 | 768 | RX queue, plus 10 ms TX slot | inverter protocol codec, command stream, state/fault tracking, stale upstream command handling (requests disable through the normal path). Safety-related: supervised by monitor against a 100 ms deadline. |
| monitor | 4 | 384 | 100 ms | Checks safety_ctrl and can_inv against a 100 ms deadline and gives the verdict that gates the IWDG refresh; supervises QM eth_net and service and reports degradation; LED patterns, statistics. Does not refresh the IWDG (section 11.3). |
| eth_net | 3 | 1024 | lwIP events | PHY management, link state, lwIP tcpip thread. QM: monitor reports degradation, never withholds the IWDG refresh. |
| service | 2 | 768 | USB/UART RX | CDC and UART3 command parser, shared command table. QM: monitor reports degradation, never withholds the IWDG refresh. |
| idle | 0 | kernel default | | |

Priority order (lead decision, v4): safety_ctrl 6 > can_inv 5 > monitor 4 > eth_net 3 > service 2. The ASIL monitor runs above the QM tasks so a QM burst cannot starve it (timing freedom from interference).

Stack sizes are estimates and will be confirmed with `uxTaskGetStackHighWaterMark`. The design uses static allocation only (`configSUPPORT_STATIC_ALLOCATION = 1`, dynamic allocation off). configTICK_RATE_HZ = 1000. configCHECK_FOR_STACK_OVERFLOW = 2.

Inter-task communication:
- CAN RX frames go from the FDCAN ISR to can_inv through a static queue.
- Requests to change the LV feed go to safety_ctrl through a queue. No other task writes PD3. The queue carries the request source, and safety_ctrl accepts enable requests only from allowed sources (section 23).
- Telemetry snapshots are shared through a double buffer with a sequence counter, so readers never block the writer.
- The monitor verdict goes to safety_ctrl through a static queue. safety_ctrl drains it inside its step. Each verdict carries a timestamp; a verdict older than 150 ms counts as a fail (section 11.3).
- safety_ctrl publishes its status as a double-buffered read-only snapshot protected by a seqlock or generation counter, so a reader preempted during the copy retries. Readers never read safety_ctrl's working state directly.
- The monitor verdict queue has depth 4. safety_ctrl drains it completely each step, and any false verdict in the drained items latches a fail.

## 4. Interrupts
Priority grouping 4 (4 preemption bits). Proposal: `configLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY = 5`. ISRs that call FreeRTOS `FromISR` APIs must use a numeric priority ≥ 5.

| IRQ | Priority | FromISR calls | Notes |
|---|---:|---|---|
| FDCAN1_IT0 (RX FIFO) | 6 | yes | Pushes frames into the queue |
| FDCAN1_IT1 (bus-off, errors) | 6 | yes | |
| ETH | 5 | yes | Hands off to eth_net |
| OTG_HS | 7 | yes | CDC |
| USART3 | 8 | yes | Console |
| EXTI1 (PB1 PHY INT_N) | 9 | yes | Sets a flag; PHY status is read in eth_net |
| DMA for ADC1 | 8 | yes | VBAT block complete |
| SysTick / PendSV | lowest (kernel) | | |

No ISR touches PD3. Fault ISRs only post events to safety_ctrl.

## 5. Module layering
```
app       app_supervisor, app_lv_sm, app_inv_host
services  svc_can_inverter, svc_eth, svc_service_port, svc_vbat, svc_watchdog, svc_log
drivers   drv_fdcan, drv_eth_mac, drv_dp83tc812, drv_usb_cdc, drv_uart, drv_adc
bsp       bsp_clock, bsp_pins, bsp_mpu, bsp_time, bsp_reset_reason
vendor    STM32CubeH7 HAL/LL, CMSIS, FreeRTOS, lwIP, USB device library
```
Public interfaces, one line each:
- `bsp_pins_init()`: sets every pin to its safe reset state, with PD3 preset low before it becomes an output. `bsp_lv_feed_set(bool)` is callable only from safety_ctrl.
- `bsp_mpu_init()`: programs the MPU regions in §7 before the caches are enabled.
- `bsp_reset_reason_get()`: decodes RCC reset flags, including IWDG.
- `drv_fdcan_init(cfg)`, `drv_fdcan_send(frame)`, `drv_fdcan_set_standby(bool)`: classic CAN or FD, with PD2 STB control.
- `drv_eth_mac_init()`, `drv_eth_tx(buf)`, `drv_eth_rx()`: descriptors and buffers in the non-cacheable region.
- `drv_dp83tc812_reset()`, `_read/_write(reg)`, `_read_mmd/_write_mmd()`, `_link_up()`, `_set_role(leader)`.
- `drv_usb_cdc_init()`, `_read()`, `_write()`; `drv_uart_init()`, `_read()`, `_write()`.
- `drv_adc_start(block_cb)`: timer-triggered scan of PA0 plus VREFINT, delivering blocks.
- `svc_vbat_get()` / vbat_if: returns {mv, sample_seq, valid}. mv is WP3's median-of-3 value with no EMA, used by the safety comparator; sample_seq increments once per new median sample (about 50 Hz). The EMA value is telemetry only.
- `svc_can_inverter_send_cmd(cmd, data)`, `_get_state(snapshot)`, `_age_ms()`.
- `svc_eth_init()`, `svc_eth_link()`.
- `svc_service_port_poll()`: line framing and dispatch to the command table.
- `svc_watchdog_supervise()`: monitor's supervision. The monitor verdict queue is the only supervision input to safety_ctrl (section 11.3).
- `app_lv_sm_request(on/off)`, `app_lv_sm_state()`.

## 6. HAL vs LL per peripheral
| Peripheral | Choice | Reason |
|---|---|---|
| RCC, PWR, GPIO, MPU, flash | HAL | One-time init; clarity matters more than speed |
| FDCAN1 | HAL | Message-RAM configuration is error-prone by hand |
| ETH MAC/DMA | HAL | ST's HAL includes the descriptor handling; buffers are placed by the linker |
| ADC1 + DMA | HAL for init, LL for runtime flag checks | |
| USB OTG_HS (FS PHY) | HAL PCD + ST USB Device library (CDC) | |
| USART3 | LL | Small interrupt-driven ring buffers |
| IWDG | LL or direct registers | Tiny, and must not depend on HAL state |
| EXTI | HAL | |

## 7. Memory placement, MPU and cache
Memory map (RM0468 §2.4, p.139–140):
- DTCM 128 KB at 0x2000 0000.
- AXI SRAM at 0x2400 0000. It is 320 KB with the default ITCM/AXI split (RM0468 Table 8, p.141).
- SRAM1 16 KB at 0x3000 0000.
- SRAM2 16 KB at 0x3000 4000.
- SRAM4 16 KB at 0x3800 0000.

Policy:
- **ETH DMA descriptors and buffers go in SRAM1 + SRAM2**, the contiguous 32 KB from 0x3000 0000 to 0x3000 7FFF. RM0468 p.139 notes that SRAM1/SRAM2 are meant for DMA buffers in the D2 domain. One MPU region of 32 KB covers both.
- That region is **Normal, non-cacheable, shareable**. AN4838 Rev 11 notes that STM32H7 has no hardware coherency and that the shareable setting behaves as non-cacheable.
- By default, SRAM is Normal, write-back, write-allocate (AN4839 Rev 2, Table 2). Without the MPU region, D-cache would break descriptor coherency.
- USB CDC buffers go in SRAM4 (0x3800 0000), in a second non-cacheable region.
- **Stacks, the FreeRTOS heap area (static objects) and time-critical data go in DTCM.** DTCM is always non-cacheable (AN4838). RM0468 p.140 names stack and heap as typical DTCM uses. DMA cannot reach DTCM, so no DMA buffer is placed there.
- .data, .bss and lwIP pools go in AXI SRAM, which stays cacheable.
- I-cache and D-cache are enabled after the MPU is configured.
- Descriptors: RM0468 p.2823 says data buffers support byte-aligned addressing. Descriptors are still aligned to 4 bytes and buffers to 32 bytes as a matter of discipline.
- ES0491 Rev 9 ETH errata and the chosen workarounds:
  - 2.24.4: use fixed-priority arbitration (DA set, TXPR clear) and store-and-forward TX.
  - 2.24.2: on an ETH bus error, issue a soft reset and rebuild the descriptors.
  - 2.24.8: do not set RWTU non-zero while RWT is zero.
  - 2.24.10 applies only to RMII 10 Mbit/s, which is not used here.
  - 2.24.11: ARP offload does not work, so leave it disabled.

Proposed MPU regions:
| # | Base | Size | Attributes |
|---|---|---|---|
| 0 | 0x3000 0000 | 32 KB | Normal, non-cacheable, shareable, XN (ETH) |
| 1 | 0x3800 0000 | 16 KB | Normal, non-cacheable, shareable, XN (USB) |
| 2 | 0x0000 0000 | 4 GB | No access (background guard, optional) |

## 8. Network stack
lwIP (STABLE-2_2_1 is the current upstream stable tag), with NO_SYS = 0 and its own tcpip thread inside eth_net.
- The DP83TC812 is brought up as follows: pulse RESET_N, wait at least T6.2 = 1 ms (SNLS654D), check PHYIDR 0x2000/0xA271, then read the link state.
- The 100BASE-T1 role defaults to Follower. It is switched to Leader through 0x1834 bit 14 if the inverter turns out to be a Follower (SNLS654D §7.4.11).
- The application protocol over Ethernet is **undefined** until the inverter vendor documents it.
- **Decision: link bring-up only.** PHY reset, ID check, link state, and role selection. lwIP is not started for control, and no Ethernet command can change the LV feed. Rationale: no protocol is published, so any Ethernet control path would be invented. Citation: inverter documentation gap (inverter-interface-facts.md, Ethernet section); SNLS654D for PHY bring-up.

## 9. VBAT ADC sampling and filtering
- ADC1_INP16 on PA0 (DS13313 p.60).
- The divider is R45 100 kOhm / R46 5.1 kOhm, both 1% 0603 (HW-LEAD item 6), so VBAT = V_PA0 x 20.6078 (pinmap.md section 3.3).
- **Source-impedance note (kept):** the source resistance R45 || R46 is about 4.85 kOhm, above the RAIN limits of 170 Ohm at 16 bits and 1,150 Ohm at 12 bits, and below 5,650 Ohm at 10 bits (DS13313 Table 80, p.164). The hardware lead keeps the divider: C47 = 100 nF acts as the charge reservoir for the ADC sample capacitor, and VBAT is close to DC (HW-LEAD item 6). A buffer would add parts without adding accuracy for this slow signal.
- **Decision: about 50 Hz sampling, longest sample time, one-point calibration.**
  - Use the longest sampling time, 810.5 ADC clock cycles (DS13313 Table 80, p.164), so the sample capacitor charges fully from the reservoir.
  - 12-bit resolution.
  - TIM6 trigger at 50 Hz, one conversion per trigger (derivation: 20 ms period). No DMA block averaging is needed at this rate.
  - Filter: **WP3 owns filtering.** The safety VBAT comparator uses WP3's median-of-3 value with no EMA. The EMA is for telemetry only. vbat_if gives safety_ctrl the unsmoothed median value.
  - Median-of-3 latency (derivation): after a step out of range, the first new sample leaves the median in range, and the second new sample makes the median out of range. So the median follows a step after 2 sample periods, up to about 40 ms.
  - Convert to mV using the factory VREFINT calibration to correct VDDA. VREFINT is 1.180/1.216/1.255 V min/typ/max (DS13313 p.95).
  - **One-point calibration:** measure VBAT with a meter at one known input and store a gain correction in the flash config block with its CRC (section 22.1). Until a calibration is stored, the nominal 20.6078 ratio is used and the status reports "uncalibrated". The accuracy that results from the 1% resistors plus ADC error is **UNVERIFIED** until measured on hardware.
  - Rationale: the hardware lead says tens of Hz is enough for this slow battery signal, and a low rate gives the reservoir time to recover between samples.
- **VBAT limits (lead decision; fixed in v1.2 against the hardware lead's OV trip analysis, see D11):**
  - Enable is allowed only when 11.5 V <= VBAT <= 43.0 V.
  - While the feed is on (LV_ENABLING or LV_ON), it is cut to FAULT_OFF when VBAT < 11.0 V or VBAT > 44.0 V.
  - Debounce: safety_ctrl counts 3 consecutive **new** out-of-range median samples, identified by sample_seq, so repeated reads of the same sample in 1 ms cycles count once.
  - VBAT fault reaction (derivation, UNVERIFIED): worst case the step happens just after a sample. Sample 1 after the step: median still in range. Sample 2: median out of range, debounce count 1. Sample 3: count 2. Sample 4: count 3, fault. That is 4 sample periods x 20 ms = 80 ms, plus up to 1 ms until the next safety_ctrl cycle, so about 81 ms. The earlier 121 ms figure counted the median latency twice.
  - Stale data: if sample_seq does not change for more than 60 ms, that is a VBAT fault (derivation: 3 sample periods).
  - Interface: vbat_if returns {mv, sample_seq, valid}.
  - Rationale: hardware lead analysis of U8 TL431AQDBZRQ1 (R50 100k, R53 5.9k, R57 150k, TI SGLS302G) with ±1 % V_REF, ±1 % resistors and I_REF 0-4 µA: at 25 °C, trip 45.02/46.55/48.11 V and release 41.85/43.41/45.05 V (min/typ/max), minimum hysteresis 2.97 V; including TL431A temperature drift, trip 44.40-49.01 V and release 41.23-45.94 V. The lowest possible trip used for plausibility is **44.4 V**. The runtime cut of 44.0 V sits only 0.4 V below that at nominal gain. With R45 100k and R46 5.1k both ±1 %, the worst-case divider gain error is +1.92 % / -1.886 % (derivation, review WP2-AC-07), so a 44.0 V reading can mean about 44.85 V true VBAT, leaving about 0.35 V before ADC TUE, VREFINT error and tempco. Software is therefore **not** guaranteed to act before the hardware cutoff (with 44.4 V lowest trip it can be the hardware that acts first); per D11 that is acceptable, because the hardware trip is itself a safe outcome. Without a stored one-point calibration, rev D builds report "uncalibrated". The enable limit of 43.0 V keeps 1.0 V hysteresis to the runtime cut. Because the hardware release can be as low as 41.23 V, the comparator may still be tripped while VBAT is inside the enable window, so on rev D the enable gate also requires OV_FAULT_MCU (PD5) to read inactive (TSR-10). The old 11-52 V window reached above the hardware trip, so between about 46.5 V and 52 V software could drive PD3 high while hardware held the feed off. The inverter LV range is 11-52 V ([INV-DOC-2] p.3); the firmware window is deliberately narrower.
  - The limits are compile-time constants. Changing them needs a lead decision.
- Analog watchdog on ADC1 for a fast over- or under-voltage event, posted to safety_ctrl, set to the runtime cut limits (below 11.0 V, above 44.0 V). Its reaction does not wait for the 50 Hz software filter or the debounce.
- Rev D adds a switched LV output readback on an ADC pin with the same divider topology (HW-LEAD item 7). It is sampled the same way, in the same scan. Net name LV_OUT_SENSE on PA6 (ADC12_INP3, R60 100k / R61 5.1k), per the hardware lead.

## 10. Safety concept for ISO 26262 ASIL D
Osama set the safety target to ISO 26262 ASIL D. This section is the firmware safety concept. It is not a safety case: no HARA, FMEDA or achieved metrics exist yet.

### 10.1 Safety goals and safe state
The safe state of this board is **LV feed off**: PD3 (LV_EN) low, held low by R49 100 kOhm, and the inverter unpowered on its LV input. Every reset, including an IWDG reset, lands in SAFE_OFF (section 12).

| ID | Safety goal | Safe state | Notes |
|---|---|---|---|
| SG1 | The LV feed shall not be on unless it was explicitly requested and VBAT is inside the enable window 11.5-43.0 V. | LV feed off | Covers unintended enable at boot, after reset, and outside the firmware VBAT window (section 9). |
| SG2 | The LV feed shall be turned off when a fault that requires it is detected: VBAT outside the runtime limits (below 11.0 V or above 44.0 V), hardware OV cutoff active (rev D), LV switch implausible (rev D), internal diagnostic fault, or loss of supervision. | LV feed off | Inverter faults cut the feed in v1 (`inv_fault_cuts_feed` = true, fixed per D9). |
| SG3 | An orderly stop shall command the inverter to Disable before the LV feed is removed, unless the fault requires an immediate cut. | LV feed off, after Disable | Disable is 0x019 data 0x00 ([INV-DOC-1], inverter-interface-facts.md, commands). |

The item-level hazard analysis and the FTTI are not available. Section 10.3 uses a proposed budget.

### 10.2 Safety requirements
FSR = functional safety requirement, TSR = technical safety requirement. Modules are those in section 5.

| ID | Requirement | Allocated to |
|---|---|---|
| FSR-01 | After every reset the LV feed shall be off, and firmware shall not enable it without a new explicit request. | bsp_pins, app_lv_sm |
| FSR-02 | The LV feed shall be enabled only on an explicit request from an allowed source, and only if 11.5 V <= VBAT <= 43.0 V, VBAT is valid, no fault is latched, the unlock policy is satisfied, and monitor has reported pass at least once. | app_lv_sm, svc_vbat, monitor |
| FSR-03 | A disable request shall send inverter Disable, wait for the inverter to report a non-enabled state or a timeout, then turn the feed off. | app_lv_sm, svc_can_inverter |
| FSR-04 | A detected safety fault shall turn the feed off and latch FAULT_OFF until an explicit clear from a source in the fault-clear mask (service port only by default), and only when the cause is gone. SELFTEST faults clear only on reset. A runtime VBAT fault is VBAT below 11.0 V or above 44.0 V for 3 consecutive new median samples (by sample_seq), or no new sample for more than 60 ms. | app_lv_sm, svc_vbat |
| FSR-05 | If safety_ctrl, can_inv or monitor stops running correctly, the MCU shall reset, which returns the feed to off. A hang in QM eth_net or service is reported as degradation and does not reset the MCU. | svc_watchdog, monitor, safety_ctrl |
| TSR-01 | PD3 output latch is written low before PD3 MODER is set to output (pinmap.md section 3.4). PD3 is push-pull, active high. | bsp_pins |
| TSR-02 | Only safety_ctrl writes PD3. The GPIOD registers are writable only in privileged mode, and the PD3 write runs in the FreeRTOS-MPU privileged SVC gateway owned by WP1, callable only by safety_ctrl (section 11.2). | bsp_pins, bsp_mpu |
| TSR-03 | safety_ctrl runs every 1 ms (configTICK_RATE_HZ = 1000) and evaluates requests, VBAT validity, faults and the rev D diagnostics each cycle. | safety_ctrl |
| TSR-04 | safety_ctrl increments a sequence counter and records a program-flow signature every cycle. | safety_ctrl |
| TSR-05 | monitor, every 100 ms, checks safety_ctrl and can_inv against a 100 ms deadline: sequence counter advanced as expected and timestamp recent. A failure gives a fail verdict, which stops the IWDG refresh. monitor also supervises QM eth_net and service and reports degradation only. | monitor |
| TSR-06 | The IWDG is refreshed only by safety_ctrl, and only when the latest monitor verdict is pass and not older than 150 ms, and safety_ctrl's program-flow signature is valid. Gate conditions are checked every 1 ms; the refresh happens at most every 50 ms. Startup grace: the verdict starts as fail; until the first monitor report, and for less than 150 ms, refresh is allowed only while in SAFE_OFF (section 13). | svc_watchdog, safety_ctrl, monitor |
| TSR-07 | IWDG timeout about 200 ms nominal, hardware-watchdog option byte so it runs from reset (RM0468 section 50.3.4). IWDG clock is the LSI (RM0468 section 50.1). | bsp, svc_watchdog |
| TSR-08 | VBAT is sampled at about 50 Hz with the longest ADC sample time, filtered by WP3, checked for plausibility, and marked invalid on ADC or range failure. vbat_if returns {mv, sample_seq, valid}. An invalid VBAT, or no new sample for more than 60 ms, blocks enable and, while the feed is on, turns it off. | svc_vbat, drv_adc, safety_ctrl |
| TSR-09 (rev D) | LV switch plausibility: compare the commanded PD3 state with the switched LV output ADC readback after a settling time. Comparison starts T_settle = 50 ms (compile-time, UNVERIFIED) after the command changes. A mismatch lasting T_plaus = 100 ms (compile-time, UNVERIFIED) is a fault: feed commanded off and latched. The switched LV output readback (net LV_OUT_SENSE on PA6, ADC12_INP3, per the hardware lead) is the main plausibility check. A PD3 IDR readback only proves the pad is not stuck and is not a substitute. | safety_ctrl, svc_vbat |
| TSR-10 (rev D) | OV_FAULT on an EXTI-capable pin: the EXTI event posts to safety_ctrl, which commands PD3 low and latches FAULT_OFF. The hardware cutoff already forces the feed off; firmware must not re-enable while OV_FAULT is active. OV_FAULT is active-high: 0 V when idle, about 4.85 V at the Q6 collector when tripped, divided to <= 3.3 V at the MCU (hardware lead). Net OV_FAULT_MCU on PD5 (EXTI5, rising edge), per the hardware lead. | safety_ctrl, bsp |
| TSR-11 | All safety-relevant RAM state is stored with an inverted copy and checked before use (UM2331 RAM_SM_3): state, fault latch, cfg, timers, debounce counters, sample_seq tracking, monitor timestamps and verdict, unlock and initialized flags, and the flow signature. The runtime config carries a CRC checked every cycle. A mismatch drives PD3 low, latches FAULT_OFF and withholds the refresh. | safety_ctrl, svc_vbat |
| TSR-12 | Configuration data in flash (CAN bitrate, VBAT calibration) carry a CRC; an invalid CRC means "not configured" and keeps the safe behaviour. | svc config, CRC unit |
| TSR-13 | ECC errors: single-bit errors are counted; a double-bit error in RAM or flash leads to the safe state through reset or FAULT_OFF. | bsp fault handlers |
| TSR-14 | Startup self-tests (reset reason, RAM test of safety data, flash CRC check, clock check, MPU configuration read-back) finish before the scheduler starts and return pass or fail. Runtime self-tests report PENDING, PASS or FAIL and have a timeout; PENDING past the timeout counts as FAIL. | bsp, safety_ctrl |
| TSR-15 | SAFE_OFF is left only when the startup self-test passed, the first monitor report has arrived, and that report is a fresh pass. | safety_ctrl |
| TSR-16 | The PD3 output is written once per cycle, after all requests of that cycle are evaluated, and disable takes precedence over enable. | safety_ctrl |
| TSR-17 | Program-flow monitoring uses a seeded rotate-left/xor signature with distant checkpoint constants, with checkpoints inside the state machine and the watchdog gate, protected by RAM_SM_3 (UM2331 CPU_SM_1). | safety_ctrl |
| TSR-18 | Boolean safety flags in RAM_SM_3 use TRUE = 0xA5A55A5A and FALSE = 0x3C3CC3C3, stored with their inverses. A read is valid only if (value XOR inverse) = 0xFFFFFFFF and value is TRUE or FALSE; anything else is a fault. Reads use volatile or barrier accessors so the compiler cannot remove them. | safety_ctrl |
| TSR-19 | Program-flow order: WDG_EVAL is the last gated step. The signature is verified and reset, then the refresh decision is made. The status snapshot is published after that decision, outside the signature. | safety_ctrl |
| TSR-20 | If the startup grace expires with no monitor pass, SUPERVISION latches and the state goes to FAULT_OFF, cleared only by reset. | safety_ctrl |

### 10.3 FTTI and reaction-time budget
The FTTI is **not specified** by Osama or by a HARA. The budget below is a proposal. All times are **derivations** from the 1 ms safety_ctrl cycle, the 100 ms monitor period, the 50 Hz VBAT sampling and the IWDG setting, unless a source is named.

| Path | Detection | Reaction | Worst case (derivation) |
|---|---|---|---|
| VBAT outside runtime limits, software path | median-of-3 with no EMA: median out of range on the 2nd new sample after the step, then debounce counts 2 and 3 on the 3rd and 4th new samples | next safety_ctrl cycle, PD3 low | 4 x 20 ms + 1 ms = about 81 ms, plus ADC conversion time (negligible). Derived, UNVERIFIED. |
| VBAT samples stop | sample_seq unchanged for more than 60 ms | next safety_ctrl cycle, PD3 low | about 60 + 1 = 61 ms. Derived, UNVERIFIED. |
| VBAT out of range, ADC analog watchdog | within one conversion | event to safety_ctrl, next cycle | about 21 ms |
| OV_FAULT (rev D) | EXTI, hardware cutoff acts independently | safety_ctrl commands PD3 low | hardware path is immediate and independent; firmware latch within about 1-2 ms |
| LV switch implausible (rev D) | readback sampled with VBAT at 50 Hz, after T_settle 50 ms | PD3 low, latch after T_plaus 100 ms | about 50 + 100 + 20 + 1 = 171 ms. Derived, UNVERIFIED; T_settle and T_plaus are UNVERIFIED. |
| safety_ctrl stuck or late | monitor check, 100 ms deadline | monitor verdict fail; if safety_ctrl is stuck it cannot refresh anyway | up to 100 ms + IWDG timeout |
| can_inv stuck | monitor check, 100 ms deadline | monitor verdict fail, safety_ctrl stops refresh | up to 100 ms + IWDG timeout |
| monitor stuck | safety_ctrl sees the verdict timestamp older than 150 ms | verdict treated as fail, refresh stopped | up to 150 ms + IWDG timeout |
| Clock failure | CSS NMI, or program flow fails | refresh stopped or reset | up to IWDG timeout |
| QM eth_net or service stuck | monitor | degradation reported only | no reset |

IWDG timing (derivation): timeout = prescaler x (RL + 1) / fLSI. With prescaler /32 (IWDG_PR PR = 011, RM0468 IWDG_PR) and RL = 199: 32 x 200 = 6400 LSI cycles. With fLSI 29.4-33.6 kHz (DS13313 Table 38, p.117) the timeout is about 190-218 ms, 200 ms at the nominal 32 kHz shown in RM0468 Figure 565. The formula itself is the standard down-counter relation; RM0468 does not print it in the text I checked, so treat the numbers as derivations to confirm on hardware.

Supervision-to-reset derivation (derived, UNVERIFIED), with gate checks every 1 ms and a refresh at most every 50 ms:
- While healthy, safety_ctrl refreshes every 50 ms. The last refresh before a fault is at most 50 ms before the fault is acted on, but a refresh can also happen just before the gates fail, so the worst case counts the full remaining IWDG timeout from the last refresh.
- can_inv stuck, or safety_ctrl late: monitor detects it within its 100 ms deadline and sends a fail verdict. Worst case about 100 ms + 218 ms = 318 ms.
- safety_ctrl stuck: it stops refreshing. Reset within one maximum IWDG timeout, about 218 ms.
- monitor stuck after a pass: the verdict becomes older than 150 ms and counts as fail. Worst case about 150 ms + 218 ms = 368 ms.
- The 218 ms is the maximum IWDG timeout at fLSI 29.4 kHz (derivation above).
- The window (about 25 ms) does not lengthen this path; it only catches refreshes that come too early.
- QM tasks are excluded from this path.

Proposed budget: worst-case supervision fault to reset is about 368 ms (monitor stuck), or about 318 ms for can_inv or safety_ctrl faults, plus boot time back to SAFE_OFF. The VBAT reaction is about 81 ms (derived, UNVERIFIED). **Decision for Osama:** confirm the FTTI. If the FTTI is shorter than about 370 ms, the monitor period, the 150 ms verdict age limit or the IWDG timeout must be reduced, or an external window watchdog is needed (section 11.4).

### 10.4 Diagnostic coverage targets
ISO 26262-5 sets these hardware architectural metrics for ASIL D: **SPFM >= 99 %, LFM >= 90 %, PMHF < 10 FIT**. These are the standard's targets, **not achieved values**. No FMEDA exists for this board. ST's FMEDA for the STM32H7 single-core series is available from ST on request (UM2331 section 4.1), and the board-level FMEDA must include the LV switch, the dividers and the supply.

### 10.5 Diagnostic mechanisms per element
Coverage levels are the ISO 26262-5 Annex D classes low / medium / high. The class named for each mechanism is the **claimed design intent**, not a measured value. UM2331 does not publish per-mechanism DC numbers; it refers to the FMEDA. Mechanisms are named by their UM2331 codes.

| Element | Mechanisms | Source | Claimed Annex D class (intent) |
|---|---|---|---|
| CPU (Cortex-M7) | Periodic core self-test (CPU_SM_0, by X-CUBE-STL or end user); control-flow monitoring (CPU_SM_1), implemented as safety_ctrl program-flow signature; HardFault exceptions (CPU_SM_3); MPU (CPU_SM_7); cache ECC (CPU_SM_10); IWDG (CPU_SM_6) | UM2331 Tables 3-12 | medium to high with STL; **UNVERIFIED** without the STL documentation |
| Flash | ECC on flash, 10-bit ECC per 256-bit word, SNECCERR/DBECCERR (FLASH_SM_7); CRC check of the image at startup and periodically (FLASH_SM_0); unused area filled with a faulting pattern (FLASH_SM_6) | RM0468 section 4.7.7 and flash overview; UM2331 Tables 25-33; AN5342 | high for ECC (intent) |
| RAM | ECC on SRAM, SECDED, always active except TCM when CPU frequency boost is used (RAM_SM_7); periodic SRAM test (RAM_SM_0); inverted copies of safety variables (RAM_SM_3) | RM0468 p.140 and RAM ECC section; AN5342 section 2, p.3; UM2331 Tables 17-24 | high for ECC (intent) |
| Clock | CSS on HSE: switches to HSI and raises NMI (CLK_SM_1); IWDG on LSI, independent of the main clock (CLK_SM_2); periodic clock configuration read-back (CLK_SM_0); optional internal clock cross-measurement (CLK_SM_3) | RM0468 section 8.5.3 and section 50.1; UM2331 Tables 39-42 | medium to high (intent) |
| ADC (VBAT, rev D readback) | Multiple acquisitions (ADC_SM_1); range and plausibility check (ADC_SM_2); periodic test against VREFINT (ADC_SM_3); configuration read-back (ADC_SM_0); one-point calibration | UM2331 Tables 80-84 | medium (intent); 1oo2 ADC (ADC_SM_4) not possible, one divider |
| GPIO output (PD3) | Configuration read-back (GPIO_SM_0); configuration lock GPIOx_LCKR (GPIO_SM_3, systematic only); loopback (GPIO_SM_2) is **not wired** on rev C. A PD3 IDR readback only proves the pad is not stuck. The rev D switched LV output readback (LV_OUT_SENSE) is the main plausibility check. | UM2331 Tables 45-48; RM0468 section 11.4.8; HW-LEAD item 7 | low on rev C, medium with rev D readback (intent) |
| CAN | Protocol error flags and counters (CAN_SM_1, detects only a small fraction of internal failures); end-to-end protection is limited because the inverter protocol has no CRC or sequence field (**UNVERIFIED** beyond the published messages); message timeout monitoring via 0x016 age and command repetition; configuration read-back (CAN_SM_0) | UM2331 Tables 161-163; [INV-DOC-1] | low to medium (intent) |
| Watchdog | IWDG on its own LSI clock (CPU_SM_6, CLK_SM_2); configuration read-back (WDG_SM_0); startup watchdog test (WDG_SM_1, a proof test, not counted during operation); gated refresh (TSR-06) | RM0468 section 50; UM2331 Tables 9, 41, 124, 125 | medium for the internal IWDG (intent). An external window watchdog (CPU_SM_5) is needed for the independent path, section 11.4 |

X-CUBE-STL implements CPU_SM_0, FLASH_SM_0 and RAM_SM_0, is delivered as object code, and is certified by TÜV Rheinland for its DC claims and SC3 development flow. It is **available on demand under NDA** (UM2331 Appendix A). Using it needs Osama's agreement, because it requires an NDA with ST. Without it, the same mechanisms must be written and qualified by us, and their coverage is **UNVERIFIED**.

### 10.6 Limitation: single LV switch element
The hardware lead notes that Q2 is a single high-side P-FET, so a drain-source short of Q2 is a single-point fault: the LV feed stays on whatever PD3, the OV cutoff or an external watchdog does on the gate side. A real ASIL B(D) + B(D) claim for the LV switch path therefore needs:
- a second, independent series switch;
- diagnostics on both switches (the rev D LV_OUT_SENSE readback covers the output, but not each switch separately);
- an FMEDA;
- an ISO 26262 development process.

Until then, no ASIL D claim can be made for the LV switch path. This is a limitation and a decision for Osama (section 23).

## 11. Freedom from interference and independence
### 11.1 Memory protection
- Use the Cortex-M7 MPU with unprivileged tasks. Two options: FreeRTOS-MPU (the MPU port), or the MPU programmed by bsp_mpu with tasks created unprivileged. **Decision:** FreeRTOS-MPU port, because it switches task regions on context switch. Whether that port is acceptable depends on the RTOS decision in section 11.5.
- Regions, in addition to the cache regions in section 7:
  - safety_ctrl: its own stack, its data, and read-only access to its inputs. Separate from monitor.
  - monitor: its own stack and data. Read-only access to the safety_ctrl sequence counter and timestamp, and to the safety_ctrl status snapshot, reading it through the seqlock or generation counter. It sends verdicts through the static verdict queue and never writes safety_ctrl RAM.
  - GPIOD registers and IWDG registers: privileged access only.
  - Other tasks (can_inv, eth_net, service): unprivileged, no access to safety_ctrl data or to PD3.
- Periodic read-back of MPU configuration (MPU_SM_0) and the FFI list in UM2331 Table 179 (BUS_SM_0, GPIO_SM_0, DMA_SM_0, NVIC_SM_0, NVIC_SM_1, FFI_SM_0, FFI_SM_1) are required.

### 11.2 PD3 ownership
safety_ctrl alone owns PD3. The write is done by a privileged gateway, and the gateway checks that the caller is safety_ctrl. No ISR writes PD3.

**WP1 owns the FreeRTOS-MPU privileged SVC gateway** for lv_output_set() and iwdg_if_refresh(). WP2 calls these interfaces and does not implement the SVC handler. Until WP1 delivers it, WP2 uses stubs.

PD2 (CAN_STB) and PD3 (LV_EN) share GPIOD, which is privileged-only. WP1 also provides a **separate privileged PD2 BSRR service that only can_inv may call**. It writes BSRR, never a read-modify-write of ODR, and checks the caller by task handle. WP1 applies **one coordinated GPIOD_LCKR lock** as the last step of BSP init, after every GPIOD pin is configured. The lock protects against systematic configuration changes only (UM2331 GPIO_SM_3).

### 11.3 monitor checks safety_ctrl and can_inv
- safety_ctrl increments a sequence counter once per 1 ms cycle and stores the tick timestamp. can_inv keeps its own sequence counter and timestamp.
- monitor, every 100 ms, checks safety_ctrl and can_inv against a 100 ms deadline: each counter advanced as expected and each timestamp is recent. It sends one verdict, pass or fail, with a sequence number and a timestamp, through a static queue.
- safety_ctrl drains the verdict queue inside its step. The queue has depth 4 and is drained completely; if any drained verdict is false, a fail is latched. A verdict older than 150 ms counts as a fail, so a monitor that passed once and then hung also stops the refresh. 150 ms allows one missed 100 ms report plus margin (derivation).
- The monitor verdict queue is the only supervision input to safety_ctrl.
- Timing freedom from interference: monitor runs at priority 4, above the QM tasks eth_net (3) and service (2) (section 3).
- eth_net and service are QM. monitor supervises them against a 1000 ms deadline and reports degradation in status and logs only, with no reset; their state never changes the verdict and never withholds the IWDG refresh.
- The IWDG refresh is done by safety_ctrl only, and only if the monitor verdict is pass and not older than 150 ms, and safety_ctrl's program-flow signature is valid.
- Startup: the scheduler does not start until the startup self-tests have finished; they return pass or fail. Runtime self-tests report PENDING, PASS or FAIL with a timeout.
- Startup grace: the monitor verdict starts as fail. Until the first monitor report, and for less than 150 ms after start, safety_ctrl may refresh the IWDG only while it is in SAFE_OFF. If the grace expires with no monitor pass, SUPERVISION latches and the state goes to FAULT_OFF, cleared only by reset. 150 ms is below the minimum IWDG timeout of about 190 ms (derived, section 10.3), so a missing monitor still causes a reset.
- SAFE_OFF is left only when the startup self-test passed, the first monitor report has arrived, and that report is a fresh pass. This removes the gap where SAFE_OFF was left before the first monitor report and the SAFE_OFF-only grace was lost.

### 11.4 Where a single-core MCU limits ASIL D
A single STM32H723 core cannot independently reach ASIL D for the LV switch path. safety_ctrl, monitor and the IWDG refresh all run on the same core, share the same clock, supply and memories, and the IWDG only resets that same MCU. Common-cause failures (clock, power, CPU) can defeat both the function and its checker. UM2331 Table 178 states that one STM32H7 device in a 1oo1 architecture achieves SIL2, and SIL3 needs two devices in 1oo2. UM2331 is written to IEC 61508; the mapping from SIL to ASIL is not made here, but the result supports the same conclusion.

Decomposition options (ISO 26262-9 decomposition notation):
- **ASIL D = D(D) plus the rev D hardware OV_FAULT path.** The hardware OV cutoff forces the feed off above about 46.5 V regardless of PD3 (pinmap.md section 2). It covers overvoltage only, not a stuck-on switch, a software fault or a supply fault at normal voltage. It is not an independent channel for SG1 or SG2 in general. Not sufficient alone.
- **ASIL B(D) + B(D) with an independent hardware path.** Element 1: the MCU firmware, developed to ASIL B(D). Element 2: hardware independent of the MCU that can force the LV feed off, for example an external window watchdog supervised by a separate clock, whose output gates LV_EN or the Q3 drive, or a hardware cutoff. The external watchdog must be refreshed by a signal that depends on safety_ctrl running correctly, and its timeout must fit the FTTI.

**Recommendation (decision for Osama):** adopt ASIL B(D) + B(D). Ask the hardware lead to add, in rev D, an external window watchdog with its own oscillator whose fault output forces LV_EN low independently of PD3, and keep the OV_FAULT input and switched LV output readback.

Hardware lead input on rev D: the candidate external window watchdogs are TPS3850-Q1 or TPS3431-Q1, with an open-drain fault output into the Q5 clamp. They need one WDI GPIO, plus an optional fault readback. **Not verified**: part choice, timing and pin are open. If chosen, safety_ctrl services WDI only when it refreshes the IWDG, under the same conditions (section 13).

Limitation: even with the external watchdog, Q2 is a single high-side P-FET, and a D-S short is a single-point fault (section 10.6). The external watchdog alone does not complete a B(D) + B(D) claim. Without an independent hardware path, the LV switch path can claim at most the integrity the single MCU reaches on its own, which is below ASIL D. Independence and freedom from interference between the two elements must be shown by a dependent-failure analysis.

### 11.5 RTOS certification
FreeRTOS is not certified to ISO 26262. SAFERTOS is the pre-certified alternative with the same API family. Options: keep FreeRTOS and qualify it in the safety case (more effort, MPU port included), or use SAFERTOS. **Decision for Osama.** Nothing is bought or requested.

### 11.6 Safety mechanism implementation rules
- RAM_SM_3 inverted copies cover all safety-relevant state listed in TSR-11. The runtime config carries a CRC checked every cycle.
- The program-flow signature is a seeded rotate-left/xor with distant checkpoint constants, with checkpoints inside the state machine and the watchdog gate, not only in the outer task wrapper. WDG_EVAL is the last gated step; the signature is verified and reset before the refresh decision, and the snapshot is published afterwards, outside the signature.
- Boolean safety flags use TRUE = 0xA5A55A5A and FALSE = 0x3C3CC3C3, with inverses and set-membership checks (TSR-18). RAM_SM_3 checks use volatile or barrier accessors.
- The read-only status snapshot uses a seqlock or generation counter.
- PD3 is written once per cycle, with disable taking precedence.
- Unlock is required in v1 per D7 (`unlock <token>` then `lv on` within 5 s; token stored in the CRC-protected config block). Integration sets `require_unlock = true`, and WP2.2 (FR-18) flips `SAFETY_REQUIRE_UNLOCK_DEFAULT` to true.

## 12. Safe state and LV-feed state machine
Hardware facts:
- PD3 high turns the feed on.
- R49 100 kΩ holds PD3 low.
- Pins are analog (high-Z) during reset (RM0468 p.511).
- The hardware OV cutoff can force the feed off regardless of PD3.

Rule: **PD3 stays low from reset until safety_ctrl deliberately enables it.** bsp_pins_init writes the low latch before switching PD3 to output.

```
RESET/BOOT -> SAFE_OFF (PD3=0, CAN transceiver standby)
SAFE_OFF   -> STANDBY_LV_OFF   startup self-test passed AND first monitor report received AND that report is a fresh pass
SAFE_OFF   -> FAULT_OFF        self-test fails (SELFTEST fault, cleared only by reset), or startup grace
                               expires with no monitor pass (SUPERVISION fault, cleared only by reset)
STANDBY_LV_OFF -> LV_ENABLING  on an explicit enable request from an allowed source,
                               AND 11.5 V <= VBAT <= 43.0 V (median, valid), AND no latched fault,
                               AND OV_FAULT not active (rev D), AND monitor has reported pass at least once;
                               PD2 (CAN_STB) driven low here so the transceiver can receive
LV_ENABLING -> LV_ON           PD3=1; inverter telemetry within T_boot (default 5 s; [INV-DOC-1] p.2: <=5 s after LV power),
                               then start the command stream
LV_ENABLING -> STANDBY_LV_OFF  on a disable request: PD3=0, PD2 back to standby
LV_ENABLING -> FAULT_OFF       no inverter telemetry within T_boot, VBAT runtime cut, or other immediate-cut fault
LV_ON       -> SHUTDOWN        on disable request (including a disable requested by can_inv for a stale upstream
                               command): send inverter Disable (0x019, 0x00) first, wait until the inverter reports
                               a non-enabled state or T_shutdown = 2000 ms (UNVERIFIED), then PD3=0
SHUTDOWN    -> STANDBY_LV_OFF  PD3=0 done
SHUTDOWN    -> FAULT_OFF       immediate-cut fault overrides SHUTDOWN
LV_ON       -> FAULT_OFF       VBAT < 11.0 V or > 44.0 V for 3 consecutive new median samples (sample_seq), VBAT invalid,
                               OV_FAULT (rev D), LV switch implausible (rev D), internal diagnostic fault,
                               supervision verdict fail, no new VBAT sample for more than 60 ms,
                               inverter fault (`inv_fault_cuts_feed` = true, fixed for v1 per D9)
FAULT_OFF   -> STANDBY_LV_OFF  only by explicit clear from a source in the fault-clear mask (service port only
                               by default), and only when the cause is gone; never for a SELFTEST fault
```
Other rules:
- After any reset, including an IWDG reset, the board comes up in SAFE_OFF and **never re-enables the LV feed automatically**.
- VBAT limits are those in section 9 (enable 11.5-43.0 V, runtime cut below 11.0 V or above 44.0 V, debounce on 3 consecutive new samples by sample_seq, stale sample_seq over 60 ms is a fault). Hardware OV comparator is primary (D11); lowest trip 44.4 V including drift (v1.4).
- **Fault clear:** accepted from the service port only by default. The fault-clear source mask is a compile-time constant, separate from the enable-source mask.
- **CAN_STB (PD2):** driven low (normal mode) from LV_ENABLING, matching section 14. The TCAN1044 cannot receive normal frames in standby, so telemetry cannot be seen before PD2 is released. PD2 returns to standby in STANDBY_LV_OFF and FAULT_OFF.
- **Stale upstream commands:** can_inv owns this. It requests disable through the normal request path; safety_ctrl has no host command timeout of its own.
- **Timing constants (compile-time, UNVERIFIED):** T_shutdown = 2000 ms, T_settle = 50 ms, T_plaus = 100 ms.
- **Output:** PD3 is written once per cycle, after all queued requests are evaluated. Disable takes precedence over enable, so an enable followed by a disable in the same cycle never turns the feed on.
- **inverter fault:** `inv_fault_cuts_feed` = true, fixed for v1 per D9. `inverter_if_is_disabled_state()` returns false while telemetry is absent.
- **Unlock:** required in v1 per D7 (`unlock <token>` then `lv on` within 5 s). Integration sets `require_unlock = true`, and WP2.2 (FR-18) flips `SAFETY_REQUIRE_UNLOCK_DEFAULT` to true.
- **Invalid state:** any invalid state value drives PD3 low, goes to FAULT_OFF and withholds the IWDG refresh.
- **Invalid config at init:** PD3 low, FAULT_OFF, internal fault latched, refresh withheld.
- EXT_GPIO PE2–PE4 stay inputs with no pulls until their levels and direction are confirmed.
- Rev D diagnostics (OV_FAULT_MCU = PD5 / EXTI5, LV_OUT_SENSE = PA6 / ADC12_INP3, per the hardware lead):
  - **LV switch plausibility (TSR-09):** each safety_ctrl cycle compares the commanded PD3 state with the switched LV output readback. The switched LV output readback is the main plausibility check; a PD3 IDR readback only proves the pad is not stuck. Commanded on but readback low, or commanded off but readback high, after T_settle = 50 ms, for T_plaus = 100 ms (compile-time constants, UNVERIFIED) leads to FAULT_OFF and a latched fault. On rev C this check is compiled out and the status reports "readback not available".
  - **OV_FAULT handling (TSR-10):** the OV_FAULT EXTI on PD5 (EXTI5, rising edge, per the hardware lead) posts an event to safety_ctrl. safety_ctrl drives PD3 low and latches FAULT_OFF. Enable is refused while OV_FAULT is active. The hardware cutoff already removes the feed; firmware adds the latch and the reporting. Active-high (0 V idle, about 4.85 V at the Q6 collector when tripped, divided to <= 3.3 V at the MCU).
  - LV_ON -> FAULT_OFF on either diagnostic.

## 13. Watchdog
- IWDG runs from the LSI. fLSI is 29.4–33.6 kHz over −40 to 125 °C (DS13313 Table 38, p.117). RM0468 §50 describes the IWDG.
- Hardware IWDG enabled by option byte, so it runs from reset (RM0468 §50.3.4). Timeout about 200 ms nominal.
- **safety_ctrl refreshes the IWDG** only when the latest monitor verdict is pass and not older than 150 ms, and safety_ctrl's own program-flow signature is valid (TSR-06). The gate conditions are checked every 1 ms, and the refresh happens at most every 50 ms. A failed gate inhibits the next refresh immediately. The refresh goes through iwdg_if_refresh(), whose privileged SVC gateway belongs to WP1.
- **Window:** WP1 configures IWDG_WINR at about 25 ms, so a refresh earlier than about 25 ms after the previous one resets the MCU (RM0468 section 50.3.3 and section 50.4.5: a reload while the counter is greater than WIN resets; reload is allowed when the counter is lower than WIN and above 0). Candidate derivation, **UNVERIFIED until WP1 computes it**: with prescaler /32 and RL = 199, the closed window is (RL - WIN) counter ticks, each tick 32 / fLSI. For 25 ms at nominal 32 kHz, RL - WIN = 25, so WIN = 174. Over fLSI 29.4-33.6 kHz (DS13313 Table 38, p.117) that is about 23.8-27.2 ms. The 50 ms refresh period is longer than the closed window and shorter than the timeout, so normal refreshes fall inside the open window.
- **Boot handoff:** WP1 writes IWDG_WINR after the startup self-tests and immediately before the scheduler starts. Writing IWDG_WINR reloads the counter (RM0468 section 50.3.3). safety_ctrl starts with last_iwdg_refresh_ms = t0, so its first refresh lands at t0 + 50 ms, inside the open window of about 27.2-190.5 ms after the previous reload (derived, UNVERIFIED). There is no first-cycle refresh, because a refresh at about 1 ms would fall inside the closed window and reset the MCU.
- monitor checks safety_ctrl and can_inv against a 100 ms deadline. eth_net and service are QM: monitor reports their degradation, and they never withhold the refresh.
- Startup grace: monitor verdict starts as fail. Until the first monitor report, and for less than 150 ms, refresh is allowed only in SAFE_OFF. SAFE_OFF is left only after self-test pass, first monitor report and fresh monitor pass. If the grace expires with no monitor pass, SUPERVISION latches and the state goes to FAULT_OFF, cleared only by reset.
- The monitor verdict queue (depth 4, drained completely, any false verdict latches a fail) is the only supervision input to safety_ctrl.
- Supervision-fault-to-reset worst case about 150 + 218 = 368 ms for a stuck monitor, about 318 ms for can_inv or safety_ctrl faults (derived, UNVERIFIED; section 10.3).
- Derivation: prescaler /32, RL = 199 gives about 190-218 ms over the LSI range (section 10.3).
- The DBGMCU IWDG freeze (DBGMCU_APB4FZ1 bit 18 IWDG1, RM0468 p.3233) is set only in DEBUG builds. Production builds leave it 0, so the IWDG keeps counting in debug halt. Build rule: PLATFORM_IWDG_DEBUG_FREEZE defaults to 0 if undefined; exactly one of BUILD_PROFILE_DEBUG or BUILD_PROFILE_RELEASE must be defined; #error if the freeze is non-zero and BUILD_PROFILE_DEBUG is not defined.
- The reset reason is logged and reported on the service port.

## 14. CAN
- **Decision: classic CAN, default 500 kbit/s, nominal sample point 87.5 %.** The inverter documentation does not publish the bitrate or classic vs FD (inverter-interface-facts.md), and 500 kbit/s is a common classic CAN rate; the default is a starting value, not an inverter-vendor fact, and stays **UNVERIFIED** for the inverter. FD stays compiled in but disabled.
- Bit timing, kernel clock 80 MHz (section 2). Derivation using RM0468 section 61.4.4 (p.2528-2529) and FDCAN_NBTP (section 61.5.7, p.2571): tq = (NBRP + 1) kernel clocks; bit time = (1 + (NTSEG1 + 1) + (NTSEG2 + 1)) tq.

| Field | Value | Meaning |
|---|---:|---|
| fdcan_ker_ck | 80 MHz | PLL2 Q (section 2) |
| NBRP | 9 | prescaler 10, tq = 125 ns |
| NTSEG1 | 12 | BS1 = 13 tq |
| NTSEG2 | 1 | BS2 = 2 tq |
| NSJW | 0 | SJW = 1 tq |

  Bit time = 10 x (1 + 13 + 2) = 160 kernel clocks = 2 us, so 500 kbit/s. Sample point = (1 + 13) / 16 = 87.5 %. 16 tq per bit is inside the 4 to 81 tq range, and BS1 = 13, BS2 = 2 and SJW = 1 are inside the segment limits of section 61.4.4 (BS1 1-16, BS2 1-8, SJW 1-4). NBTP and DBTP are writable only while CCCR.INIT and CCCR.CCE are set (RM0468 section 61.5.7). SJW is kept at 1 tq because NBTP says NSJW should be smaller than NTSEG2. Other bitrates use the same 16 tq layout where the 80 MHz clock divides exactly; the timing table for 125, 250 and 1000 kbit/s is computed in WP4 and checked the same way.
- **Configuration:** the bitrate and classic/FD flag are held in a flash config block with a CRC-32 from the CRC unit (CRC_SM_0, UM2331 Table 63), together with the VBAT calibration. It can be changed over the service port (USB CDC or UART3) with a new command, only while the LV feed is off. A missing or invalid CRC means "not configured".
- **Bus-silent until configured:** while not configured, FDCAN1 runs in bus monitoring mode, FDCAN_CCCR.MON = 1, in which it can receive but sends only recessive bits, including ACK and error flags (RM0468 section 61.4, "Bus monitoring mode"). Monitoring mode is chosen over restricted operation mode (CCCR.ASM), because restricted mode still acknowledges valid frames (RM0468, "Restricted operation mode"). The transceiver also stays in standby (PD2 pulled up by R14) until LV_ENABLING. Once configured with a valid CRC, the controller may leave monitoring mode, but it still transmits nothing until the LV feed sequence allows it.
- Hold PD2 low (normal mode) only from LV_ENABLING onward. At boot the transceiver is in standby (pinmap.md §3.8).
- can_inv decodes 0x016 (state, fault bits, ms since last command) and sends 0x019 commands.
- In v1 the board is a supervisory node (D5) and does not repeat a host motion command stream; it sends only supervisory Disable (0x00) and Clear Faults (0xFF). If a future controlling-host mode is added, periodic command repetition at T_cmd (default 100 ms, well under the 1000 ms CanTimeoutMs seen in [INV-DOC-1] p.52; both configurable) applies.
- If the upstream command source goes stale, send Disable (0x00) rather than letting the inverter time out. This is a proposal for Osama to confirm.
- ES0491 2.22.2 (Tx buffer plus Tx FIFO ordering): use the Tx FIFO only.

## 15. USB service port and command set
USB CDC ACM device on the OTG_HS embedded FS PHY (PA11/PA12).
- VBUS is not sensed, so B-session valid must be forced (pinmap.md §3.7).
- The same ASCII command set runs on UART3.

Commands:
| Command | Action |
|---|---|
| `help` | List commands |
| `info` | Firmware version, reset reason, uptime |
| `status` | LV state, VBAT, inverter state and faults, CAN and ETH link |
| `unlock <token>` | Authenticate against the CRC-protected token hash in flash config and open a 5 s unlock window for `lv on` (D7) |
| `lv on` / `lv off` | Request LV feed on (requires active 5 s unlock per D7) or off (always allowed); goes through safety_ctrl |
| `fault clear` | Clear a board fault if its cause is gone. The service port is the only fault-clear source by default (section 12). |
| `inv cmd <disable\|clear>` | Send supervisory Disable (0x00) or Clear Faults (0xFF when Faulted) per D5; torque and velocity commands are not offered in v1 |
| `inv eeprom get <id>` | Read an inverter EEPROM parameter, only when the inverter is in ReadyToSwitch ([INV-DOC-1] p.55); EEPROM set is not offered in v1 (CD-04) |
| `can stats` | Counters and bus-off count |
| `can config <bitrate>` | Configure classic CAN bitrate (125k, 250k, 500k default, or 1000k) in the CRC-protected flash config block; allowed only while LV feed is off (section 14) |
| `vbat cal <mV>` | One-point VBAT gain calibration against a meter reading (LV feed off only; +/-5 % gain bound, CD-03; section 9, D11) |
| `phy dump` / `phy role <leader\|follower>` | PHY registers and role |
| `gpio` | Read EXT_GPIO inputs |
| `log level <n>` | Log verbosity |
| `reboot` | Software reset; the LV feed stays off afterwards |
| `dfu` | Optional: jump to the bootloader |

Enabling the LV feed over USB or UART requires an unlock step in v1 per D7 (`unlock <token>` then `lv on` within 5 s); integration sets `require_unlock = true`, and WP2.2 (FR-18) flips `SAFETY_REQUIRE_UNLOCK_DEFAULT` to true. Motion commands (torque/vel) and EEPROM set are not offered in v1 (D5, CD-04).

## 16. Bootloader and update (optional)
- The ROM bootloader supports USART, I2C, SPI, FDCAN and USB-DFU (DS13313 p.22). BOOT0 is tied low and has no external control (pinmap.md §3.2).
- Option A: a small custom bootloader in flash sectors 0–1. It stays in the bootloader on a magic word in backup registers or on a service-port request, and supports CDC or UART update with CRC and image signature or version check.
- Option B: the application jumps to the ROM bootloader on command.
- Recommendation: defer this until Osama decides. Flash layout reserves sectors 0–1 for a bootloader either way.

## 17. Memory budget (estimates only)
| Item | Flash | RAM |
|---|---:|---:|
| HAL/LL + CMSIS | ~40 KB | ~1 KB |
| FreeRTOS | ~10 KB | ~2 KB + stacks |
| Task stacks (sum of §3) | | ~14 KB DTCM |
| lwIP | ~60 KB | ~30 KB |
| USB device + CDC | ~15 KB | ~4 KB SRAM4 |
| ETH descriptors + buffers (8 RX + 4 TX × ~1536 B) | | ~20 KB SRAM1/2 |
| Application + services | ~40 KB | ~8 KB |
| Optional bootloader | 128–256 KB reserved | |
| **Total estimate** | **~170 KB of 1 MB** (plus bootloader reserve) | **~80 KB of 564 KB** |

These are engineering estimates, not measurements. They will be replaced by .map file numbers after WP1.

## 18. Toolchain and CI
- arm-none-eabi-gcc. 14.2.1 is installed on the box.
- CMake with Ninja. CMake is **not installed** on the box and must be added to the CI image.
- STM32CubeH7 v1.13.1 (latest tag on GitHub at the time of writing), pinned by tag, with submodules vendored.
- cppcheck 2.17.1 (installed) with the MISRA C:2012 addon.
- Unity v2.7.0 and CMock for host unit tests.
- Docker CI image, run locally or in GitHub Actions. Nothing gets pushed unless Osama asks.
- Build flags: `-Wall -Wextra -Werror -Wconversion -Wshadow -Wdouble-promotion -fstack-usage`, plus a stack-usage report.

## 19. Test plan
- **Host unit tests (Unity/CMock):**
  - inverter codec: 0x019 packing, 0x016 decoding, little-endian, scaling.
  - LV state machine: every transition and guard, including reset into SAFE_OFF and no auto-enable.
  - VBAT conversion and filters, and threshold hysteresis.
  - Command parser, watchdog refresh gating (monitor verdict, program flow, startup grace), QM degradation reporting.
- **Target tests** (need hardware, run by Osama; we do not touch hardware):
  - PD3 low through reset and boot, checked on a scope.
  - CAN bring-up and STB timing.
  - PHY ID and link, both roles.
  - USB enumeration without VBUS sense.
  - VBAT accuracy across 9–60 V.
  - IWDG reset recovery into SAFE_OFF.
- **Static analysis:** strict-warnings build, cppcheck with MISRA addon, clang-tidy.
- **Coverage:** for safety-related modules (safety_ctrl, watchdog gating, VBAT plausibility) 100 % statement and 100 % branch, with MCDC recommended for ASIL D. Other modules: 90 % statement / 80 % branch as a proposal.
- **Fault injection (host):** stuck safety_ctrl or can_inv sequence counter, stale monitor verdict, QM task hang (must not withhold refresh), invalid VBAT, rev D readback mismatch, OV_FAULT event, corrupted config CRC.

## 20. MISRA C:2012 approach
- MISRA C:2012 with Amendments 1–2, plus CERT C, applied from the first line.
- Scope is our code only: bsp, drivers, services and app. Vendor code is excluded: STM32CubeH7 HAL/LL, CMSIS, FreeRTOS, lwIP, USB library. The exclusion is recorded once in the deviation record.
- Deviations need a written record: rule, location, reason, risk, mitigation, approver (Lead, then Osama).
- No dynamic allocation after init. No recursion. Fixed-width types from stdint.

## 21. Work packages
| WP | Scope | Inputs | Outputs / interfaces | Depends on |
|---|---|---|---|---|
| WP1 Platform | CMake, linker script with DTCM/SRAM1/2/SRAM4 sections, startup, clocks, MPU, cache, pins safe state, reset reason, FreeRTOS-MPU privileged SVC gateway for lv_output_set() and iwdg_if_refresh(), separate privileged PD2 BSRR service callable only by can_inv, one coordinated GPIOD_LCKR lock at end of BSP init, IWDG with IWDG_WINR window written after startup self-tests and immediately before scheduler start, startup self-tests before scheduler start, static monitor verdict queue and status snapshot buffers | pinmap.md | bsp_* API, lv_output_if, iwdg_if, PD2 service | none |
| WP2 LV safety | safety_ctrl task, LV state machine, PD3 ownership, gated IWDG refresh, fault handling, rev D diagnostic hooks | §10, §11, §12, §13 | app_lv_sm_*, request queue | WP1 |
| WP3 VBAT | ADC1 + TIM6, VREFINT compensation, median of 3 for safety, EMA for telemetry only, sample_seq | §9 | vbat_if {mv = median, sample_seq, valid} | WP1 |
| WP4 CAN | FDCAN driver, STB control, inverter codec, can_inv task, command stream | inverter-interface-facts.md §1 | svc_can_inverter_* | WP1 |
| WP5 Ethernet | ETH MAC driver, DP83TC812 driver, lwIP port, link management | §7, §8 | svc_eth_* | WP1 |
| WP6 Service port | USB CDC (VBUS override), UART3, command table | §15 | svc_service_port_* | WP1, and WP2–WP5 interfaces as stubs |
| WP7 Supervision | monitor task (safety_ctrl and can_inv against 100 ms deadline, QM degradation reporting for eth_net and service), LEDs, logging. IWDG refresh logic is in WP2. | §11, §13 | svc_watchdog_* | WP1 |
| WP8 Test/CI | Docker image, CI pipeline, Unity/CMock harness, MISRA setup | §18–20 | CI scripts | WP1 |

Each WP is built against the frozen interface headers from WP1. Reviewer checks WP1 and WP2 early, before the rest are merged.

## 22. Open assumptions, resolved items and hardware lead answers
### 22.0 Open assumptions (still unverified)
| # | Assumption | Firmware behaviour that keeps it safe |
|---|---|---|
| A1 | inverter EXT_GPIO_0/1/2 voltage levels, direction and function are unknown. HW-LEAD item 1: 3.3 V is an unverified assumption; R34-R36 feed clamps into +3V3. **Decision: inputs only.** | PE2–PE4 stay inputs with no pulls and are never driven. Readings are reported as raw only. |
| A2 | ENCODER_POWER current limit and direction are unknown. HW-LEAD item 2: the limit is unknown; F3 is board protection by intent. **Decision: no firmware impact.** | Passive pass-through. Nothing in firmware depends on it. |
| A3 | inverter internal CAN termination is unknown. HW-LEAD item 3: J5 enables split termination, fitted only if this board is a physical bus end. **Decision: no firmware impact.** | J5 is a hardware choice. Firmware reports CAN error counters and bus-off. |
| A4 | CAN bitrate and classic/FD are unknown | Default classic 500 kbit/s, held in a CRC-protected flash config block and changeable over the service port. Bus monitoring mode and transceiver standby until configured. Still UNVERIFIED for the inverter. |
| A5 | Ethernet protocol and inverter T1 role are unknown | Link bring-up only. Role switchable by MDIO. No Ethernet control path. |
| A6 | CanTimeoutMs default of 1000 ms is taken from a doc dump | T_cmd is configurable and defaults to 100 ms. |

### 22.1 Resolved by firmware decision
| Item | Decision | Rationale | Citation |
|---|---|---|---|
| RTOS and clock | FreeRTOS, static allocation, 400 MHz VOS1. Approved by Osama. | Keeps TCM ECC active; enough performance. | DS13313 Table 12 p.90; RM0468 p.140 |
| Safety target | ISO 26262 ASIL D. Set by Osama. | Sections 10 and 11. | ISO 26262-5 metrics as targets |
| CAN default | Classic 500 kbit/s, SP 87.5 %, 80 MHz kernel clock from PLL2 Q; CRC-protected flash config, changeable over the service port; bus monitoring mode until configured. | Bitrate unpublished; silent start cannot disturb a bus at the wrong bitrate. | RM0468 section 61.4.4 p.2528-2529, section 61.5.7 p.2571, FDCANSEL p.393, bus monitoring mode; DS13313 Table 41; [INV-DOC-1] |
| Ethernet | Link bring-up only. | No protocol published. | inverter documentation (inverter-interface-facts.md); SNLS654D |
| EXT_GPIO | Inputs only, no pulls, never driven. | Level unverified; clamps into +3V3. | HW-LEAD item 1 |
| ENCODER_POWER | No firmware impact. | Passive pass-through. | HW-LEAD item 2 |
| CAN termination | No firmware impact. | J5 is a hardware fit option. | HW-LEAD item 3 |
| VBAT PA0 | About 50 Hz, longest sample time 810.5 cycles, one-point calibration. | Slow signal; reservoir needs recovery time; hardware lead advice. | HW-LEAD item 6; DS13313 Table 80 p.164 |
| USB VBUS | Disable VBUS sensing; force B-session valid. | Device-only port, intentional. | HW-LEAD item 5; RM0468 p.2646, p.2666 |
| T1 role | Default Follower; firmware can set Leader via 0x1834 bit 14. | Strap default. | HW-LEAD item 4; SNLS654D section 7.4.11 |
| Rev D | OV_FAULT EXTI input (OV_FAULT_MCU = PD5, EXTI5) and switched LV output ADC readback (LV_OUT_SENSE = PA6, ADC12_INP3) per the hardware lead. | Gives observability the rev C board lacks. | HW-LEAD item 7 |
| VBAT limits | Enable only 11.5-43.0 V; runtime cut below 11.0 V or above 44.0 V; debounce 3 consecutive new median samples by sample_seq (about 60 ms, derived). | Hardware OV comparator is the primary barrier (D11); lowest trip 44.4 V including drift (typ 46.55 V, release 41.23-45.94 V). | DESIGN_NOTE rev C; lead decision |
| Supervision | IWDG refresh gated only on safety_ctrl program-flow signature and monitor verdict; monitor checks safety_ctrl and can_inv at 100 ms; eth_net and service QM. | A QM hang must not reset the MCU and drop LV. | Lead decision |
| Fault clear | Service port only by default; separate compile-time mask. | Limits who can clear a latched fault. | Lead decision |
| Privileged gateway | WP1 owns the FreeRTOS-MPU SVC gateway for lv_output_set() and iwdg_if_refresh(), a can_inv-only PD2 BSRR service, and one GPIOD LCKR lock. | One owner for privileged code; PD2 and PD3 share GPIOD. | Lead decision |
| Priorities | safety_ctrl 6, can_inv 5, monitor 4, eth_net 3, service 2. | Timing freedom from interference: monitor above QM tasks. | Lead decision, review AC-02 |
| Monitor verdict | Static queue drained by safety_ctrl; older than 150 ms = fail; status as double-buffered read-only snapshot. | Avoids torn reads and cross-region writes under the MPU. | Lead decision, review ED-04, ED-05 |
| IWDG cadence | Gates checked every 1 ms, refresh at most every 50 ms, window about 25 ms (UNVERIFIED), debug freeze DEBUG only. | Allows the IWDG window; fewer SVC calls. | Lead decision, review ED-12, AC-04 |
| VBAT interface | WP3 filters; vbat_if {mv, sample_seq, valid}; debounce by sample_seq; stale over 60 ms is a fault. | Separates 50 Hz samples from 1 ms cycles. | Lead decision, review AC-01 |
| inverter fault | inv_fault_cuts_feed = true, fixed for v1 (D9). | Fail-safe. | Lead decision |

### 22.2 Still unverified
- inverter CAN bitrate, classic vs FD.
- inverter Ethernet protocol and T1 role.
- EXT_GPIO levels.
- ENCODER_POWER limit.
- inverter internal termination.
- Rev D pins OV_FAULT_MCU = PD5 (EXTI5, rising, active-high) and LV_OUT_SENSE = PA6 (ADC12_INP3, divider 100k/5.1k) per the hardware lead; not yet checked against the schematic.
- Hardware OV worst case answered (v1.4): trip 44.40-49.01 V, release 41.23-45.94 V including drift.
- External window watchdog choice (TPS3850-Q1 or TPS3431-Q1), timing and WDI pin.
- T_shutdown 2000 ms, T_settle 50 ms, T_plaus 100 ms.
- IWDG_WINR window value (about 25 ms), until WP1 computes it.
- Supervision-to-reset worst case of about 368 ms (derived).
- Achieved diagnostic coverage and PMHF.
- FTTI.
- VBAT accuracy after calibration.

## 23. Architecture decisions (v1.1-v1.3, firmware lead, 2026-12-28)
Answered earlier: FreeRTOS at 400 MHz / VOS1; safety target ASIL D.

All items below are decided by the firmware lead. Nothing here buys anything; items that would cost money are listed as options, not dependencies.

| # | Topic | Decision | Rationale |
|---|---|---|---|
| D1 | ASIL D decomposition | **Claim: "ASIL D architecture, not achieved". KDI-1 rev D is a QM board with documented safety mechanisms** (hardware lead decision: no external window watchdog and no second series switch in rev D; both are rev E candidates; no FMEDA). Firmware keeps the ASIL D-oriented mechanisms (IWDG gating, self-tests, program flow, RAM_SM_3, LV state machine) and the B(D)+B(D) hooks: WP1 provides a REV_E-gated `ext_wdg_if` stub, compiled out for rev C and rev D. Rev D stuck-on LV_EN diagnostic is the PA6 LV_OUT_SENSE readback. | A single-core MCU cannot reach ASIL D alone, and the Q2 D-S short is a single-point fault that only hardware can remove. |
| D2 | RTOS certification | Keep FreeRTOS (static allocation, MPU port). All kernel calls go through a thin `osal_*` wrapper limited to the services we use, so a later swap to a certified kernel touches one module. Qualification evidence per ISO 26262-8 clause 12 (software component qualification) is planned in WP8. A certified kernel is an option for Osama, not a dependency. | No purchase; keeps the migration cost bounded. |
| D3 | Startup and runtime self-tests | Own self-tests, no X-CUBE-STL: CPU core register and ALU test, flash CRC with the hardware CRC unit (startup full, runtime incremental), RAM March C at startup and incremental runtime test on safety RAM, clock cross-check of HSE against LSI with a timer, plus the existing program-flow signature and RAM_SM_3 inverse copies. Diagnostic coverage is estimated per element in the FMEDA. | No NDA or licence step; mechanisms are standard ISO 26262-5 Annex D techniques. |
| D4 | FTTI | Design target FTTI = 500 ms for SG "LV feed must be off when it should be off". Budgets: supervision-to-reset about 368 ms (derived), VBAT reaction about 81 ms (derived), both inside 500 ms. VBAT limits are fixed per v1.2 and D11. | No customer FTTI given; 500 ms covers the derived worst cases with margin and is recorded as an assumption to confirm at system level. |
| D5 | CAN role | The board is a supervisory node, not a motion controller: it sends only Disable (and the enable-state handshake the inverter needs), monitors inverter state and faults, and forwards telemetry. It never sends torque or speed commands. | Smallest command authority; keeps can_inv simple and reviewable. |
| D6 | Loss of upstream source | On loss of the enabling source (service-port session timeout of 30 s, configurable at build time, **UNVERIFIED** against system needs; or, later, CAN host timeout), the board sends Disable and then cuts the LV feed after T_shutdown. It does not rely only on the inverter CAN timeout. | Two independent actions; does not depend on an unverified inverter timeout. |
| D7 | LV enable sources | v1: service port only (USB CDC or UART3), with an unlock step: `unlock <token>` then `lv on` within 5 s, token held in the CRC-protected config block. CAN and Ethernet cannot enable the feed in v1. Any source can request off. | Least privilege; off is always allowed. |
| D8 | Bootloader | No custom bootloader in v1. Programming is over SWD only. A signed-image bootloader over USB is a later work package. | Removes a large safety and security surface from v1. |
| D9 | Inverter fault | `inv_fault_cuts_feed` = true, fixed for v1. | Fail-safe. |
| D10 | Repo and branches | osamaKhalid122/kestrel-drive-interface, firmware under /firmware, one feature branch per work package, never main. | Matches the repo layout. |
| D11 | Overvoltage barrier order | The hardware OV comparator (U8, OV_FAULT_MCU on PD5) is the primary overvoltage barrier. The software runtime cut at 44.0 V is a secondary, independent layer. It is not required to trip before hardware, and either one tripping first is a safe outcome (feed off). The 44.0 V value stays fixed. A one-point VBAT calibration (section 9) is performed at bring-up, and the measured accuracy is recorded. Tighter resistors (0.1 %) are a rev E candidate for the hardware lead. | Both outcomes reach the safe state. Lowering the cut further would eat into the 43.0 V enable hysteresis and the inverter's operating range, and gains nothing for safety. |

Work package order: WP1 Platform, then WP8 Test/CI (includes review item FR-12: allowlist keyed to symbol or line with fixed-string matching), then WP3, WP4, WP7, WP5, WP6.

For the hardware lead (direct contact):
1. Rev D pins: answered (OV_FAULT_MCU PD5/EXTI5, LV_OUT_SENSE PA6/ADC12_INP3); to be checked against the schematic.
2. External window watchdog and 3. second series switch: not in rev D, rev E candidates (D1).
4. OV trip and release worst case answered (v1.4): trip 44.40-49.01 V, release 41.23-45.94 V including TL431A drift; 44.4 V is the lowest trip.

## 24. Interface contracts
Cross-WP C interfaces for parallel development are frozen in `firmware/contracts/` (`include/`, `stubs/`, `check.sh`, `README.md`).

**Freeze rule:** every header in `firmware/contracts/include/` is frozen. Work packages consume read-only copies and must not edit them locally; any change requires a written proposal to and approval from the firmware lead.

### Headers and ownership
| Header | Owner / Implementer | Consumers | Summary |
|---|---|---|---|
| `osal.h` | WP1 Platform | WP2–WP7 | Sole OSAL header (D2); static-only FreeRTOS-MPU wrapper. |
| `vbat_telemetry_if.h` | WP3 VBAT | WP6, WP7 | EMA telemetry, VDDA/gain snapshot, one-point calibration (safety median-of-3 stays in WP2 `vbat_if.h`). |
| `can_inv_if.h` | WP4 CAN | WP6, WP7 (and WP2 via `inverter_if.h`) | Supervisory CAN API (Disable 0x00, Clear Faults 0xFF, EEPROM get); consumes WP1 `bsp_pd2.h` and `bsp_svc.h`. |
| `eth_if.h` | WP5 Ethernet | WP6, WP7 | DP83TC812 100BASE-T1 link bring-up, role select, MDIO dump only; no LV enable authority. |
| `service_port_if.h` | WP6 Service Port | WP1/integration, WP7 | Shared USB CDC + UART3 ASCII command table, D7 5 s unlock, D6 30 s session timeout. |
| `supervision_if.h` | WP7 Supervision | WP4, WP5, WP6 | Task check-in, verdict readback, QM degradation, LEDs (PE5/PE6), static log ring; sits on WP1 `bsp_verdict_q.h`. |
| `telemetry_if.h` | WP7 Supervision | WP6 (and future WP5 publisher) | Unified read-only system status snapshot across WP1–WP7. |

### Contract decisions (CD-01..CD-11)
- **CD-01 (`osal.h`):** Opaque static control-block storage sizes (64 words task, 32 words queue/mutex/sem), verified by WP1 `_Static_assert`.
- **CD-02 (`osal.h`):** Kernel surface restricted to static task/queue/mutex/binary-sem create, delay-until, tick, ISR queue-send/sem-give, and task critical sections (D2).
- **CD-03 (`vbat_telemetry_if.h`):** One-point VBAT calibration gated to LV off with +/-5 % gain sanity bound (section 9, D11).
- **CD-04 (`can_inv_if.h`):** Supervisory command surface limited to Disable (0x00), Clear Faults (0xFF when Faulted), and EEPROM get (ReadyToSwitch); torque/velocity commands and EEPROM set are not offered in v1 (D5).
- **CD-05 (`can_inv_if.h`):** Supported classic CAN bitrates are 125k, 250k, 500k (default), and 1000k bps (16 tq from 80 MHz PLL2Q), changeable only while LV is off (section 14).
- **CD-06 (`eth_if.h`):** `eth_if_publish_telemetry()` stays in the header and returns `ETH_IF_ERR_UNSUPPORTED` in v1 (section 8, D7).
- **CD-07 (`service_port_if.h`):** Default D6 service-port session timeout is 30 s (build-time configurable, UNVERIFIED).
- **CD-08 (`service_port_if.h`):** Static service-port limits: max 24 commands, 128-byte line buffer, 8 tokenized arguments.
- **CD-09 (`supervision_if.h`):** `can_inv`/`eth_net`/`service` push liveness via `supervision_checkin()`; WP7 polls WP2 `safety_ctrl_sequence()` (ED-25).
- **CD-10 (`supervision_if.h`):** Static log entries bounded to 96 bytes; secrets and unlock tokens must never be logged.
- **CD-11 (`telemetry_if.h`):** Safety summary mirrored with plain `uint32_t`/`bool` fields so `firmware/contracts/include/` stays self-contained.
