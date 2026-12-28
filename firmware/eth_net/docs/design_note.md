# KDI-1 WP5 Ethernet networking - design note, Rev 3 (final review fixes WP5-01..05)

Architecture: firmware architecture v1.5 and pinmap. Contract: eth_if.h (contracts v1.2 frozen baseline; identical to v1.1).
Phase B: full link bring-up implementation, request marshalling, INT_N handling, MAC/DMA configuration and bus-error recovery, host tests and gate.

## 1. Modules

| Module | File | Role |
|---|---|---|
| drv_dp83tc812 | include/drv_dp83tc812.h, src/drv_dp83tc812.c | PHY reset state machine, Clause-22 MDIO, Clause-45-over-Clause-22 MMD access, PHY ID check, link state, MISR1 link-change interrupt enable, Leader/Follower role |
| drv_eth_mac | include/drv_eth_mac.h, src/drv_eth_mac.c | Descriptor and buffer objects, descriptor build, ES0491 workaround constants and checks, bus-error counter |
| svc_eth | include/svc_eth.h, src/svc_eth.c | eth_net task, link bring-up service, eth_if implementation, snapshot |
| eth_bsp_if | include/eth_bsp_if.h | WP5-local privileged BSP hook interface (MDIO, PB0, tick, ETH registers, DMA memory, INT_N flag); src/eth_hw_port.h is a compatibility include |
| eth_bsp_fake | tests/fakes/eth_bsp_fake.c | Host fake of the privileged hooks |

eth_net: priority 3 (OSAL_PRIO_ETH_NET), QM, unprivileged, 1024-word stack (architecture v1.5 Section 3, eth_if.h). v1 does link bring-up only; lwIP is not started (architecture v1.5 Section 8). No LV enable and no inverter control (D5, D7).

## 2. API surface

Contract eth_if.h, implemented in src/svc_eth.c:
- eth_if_get_snapshot(eth_snapshot_t *out_snap): copies the published snapshot through a bounded seqlock-style retry (SVC_ETH_SNAPSHOT_MAX_TRIES = 3).
- eth_if_set_role(eth_role_t role): rejects an invalid role with ETH_IF_ERR_PARAM, returns ETH_IF_ERR_NOT_INIT before init. Phase A applies the role directly; Phase B marshals it through the eth_net request queue (see CI-WP5-04).
- eth_if_phy_read_reg(uint8_t reg_addr, uint16_t *out_val), eth_if_phy_read_mmd(uint8_t devad, uint16_t reg_addr, uint16_t *out_val).
- eth_if_publish_telemetry(const uint8_t *payload, uint32_t payload_len): NULL, length 0 or length > ETH_IF_MAX_PAYLOAD (1472) returns ETH_IF_ERR_PARAM; 1..1472 returns ETH_IF_ERR_UNSUPPORTED (CD-06).

WP5 service API: svc_eth_init(const eth_hw_port_t *port, uint8_t phy_addr), svc_eth_task(void *arg), svc_eth_step(void), svc_eth_is_initialised(void).

PHY driver API: dp83tc812_init, dp83tc812_reset_start, dp83tc812_reset_poll, dp83tc812_reset_state, dp83tc812_read_reg, dp83tc812_write_reg, dp83tc812_read_mmd, dp83tc812_write_mmd, dp83tc812_check_id, dp83tc812_read_link, dp83tc812_enable_link_irq, dp83tc812_set_role.

## 3. PHY reset, PB0 open-drain

PB0 (ETH_PHY_RST_N) is open-drain. Rev D has external pull-up R22 10 kohm from ETH_PHY_RST_N to VDDMAC_PHY (+3V3 via FB3), with no series resistor or RC (KDI-1 rev D schematic, hardware lead). WP1 drives PB0 low (open-drain) at boot. WP5 releases it by writing GPIOB_BSRR bit 0 (0x00000001, RM0468 Rev 3 Section 11.4.7); the pin goes high-Z and R22 pulls it high. Assert writes BSRR bit 16 (0x00010000).

Timing, TI SNLS654D (DP83TC812S-Q1/R-Q1, Rev D, July 2026):
- T6.1 minimum reset pulse width 720 ns. The pin table says asserting RESET_N low for at least 1 us forces a reset.
- T6.2 reset to SMI ready (post-reset wait before MDC preamble) 1 ms.

Sequence: dp83tc812_reset_start re-asserts PB0 low (idempotent if WP1 already holds it) and records the tick. The PHY is released only after DP83TC812_RESET_LOW_MIN_MS = 2 ms has elapsed from that point, then MDIO starts only after DP83TC812_POST_RESET_WAIT_MS = 2 ms from release. Both are 2 ms so that 1 ms tick quantisation still leaves at least 1 ms. 2 ms covers T6.1 (720 ns) and the 1 us pin-table figure.

Guarantee of the minimum low time: the low interval WP5 measures starts no earlier than WP1's boot assert, so the time PB0 is low, counted from WP1's assert, is at least the 2 ms WP5 waits. WP1 does not export its assert timestamp and no frozen header provides one, so the argument relies on WP1 asserting before WP5 runs (integration note IR-WP5-04). UNVERIFIED on hardware.

On rev D the PHY may leave reset before firmware runs (R22 pull-up), so strap latching depends on power-up timing. WP1's boot re-reset covers this. A rev E candidate (pull-down or supervisor-gated RESET_N) is logged with the hardware lead. QM, not a safety dependency.

## 4. PHY registers

- PHYIDR1 reset 0x2000 (SNLS654D Section 8.2.3), PHYIDR2 reset 0xA271 (Section 8.2.4). dp83tc812_check_id compares both.
- Role: MMD1_PMA_CTRL_2 offset 0x1834 bit 14, 0 = Follower, 1 = Leader (SNLS654D Section 7.4.11.1 and Section 8.2.95). Default Follower (pinmap). Read-modify-write keeps the other bits.
- Extended registers: REGCR 0x0D and ADDAR 0x0E; function 00 = address, function 01 = data without post-increment (SNLS654D Section 7.4.13.2-7.4.13.4). 0x1834 lies in MMD1 (DEVAD 1, 0x1000-0x1FFF).
- Link: BMSR bit 2, latch low, read twice (SNLS654D Section 8.2.2).
- MISR1 0x12 bit 5 enables the link-status-change interrupt (SNLS654D MISR1). INT_N is PB1/EXTI1; the ISR only sets a flag and MDIO runs in task context (Phase B).

## 5. ETH MAC/DMA

8 RX + 4 TX descriptors, 1536 B buffers, descriptors 4-byte aligned, buffers 32-byte aligned, in SRAM1+SRAM2 at 0x30000000 (platform MPU R5: non-cacheable, shareable, XN). ES0491 Rev 9: 2.24.4 fixed priority with DA set and TXPR clear, Tx store-and-forward; 2.24.2 on DMA bus error soft reset, rebuild descriptors, increment bus_error_count; 2.24.8 never set RWTU non-zero while RWT is zero; 2.24.11 keep ARP offload disabled (ETH_MACCR ARPEN bit 31, RM0468 Rev 3).

## 6. Concurrency and supervision (contracts v1.2)

- No osal_critical_enter/exit anywhere in WP5 (KC-01: removed from public osal.h). The snapshot uses a sequence counter with a bounded retry.
- No OSAL_WAIT_FOREVER in WP5; every MDIO and snapshot wait is bounded (KC-04).
- eth_net checks in with supervision_checkin_qm(SUPERVISION_QM_TASK_ETH_NET, seq, osal_tick_ms()) once per step (KC-06). QM check-in never affects the IWDG.
- Held code released: payload bound 1472 and the QM check-in were written against the v1.1 signatures and compile against the current contract copies.

## 7. Section and alignment requirements for WP1

| Section | Contents | Alignment | Target memory |
|---|---|---|---|
| .kdi1_eth_dma_desc | RX/TX descriptors | 4 B | SRAM1+SRAM2 0x30000000 |
| .kdi1_eth_dma_buf | 8 RX + 4 TX x 1536 B buffers | 32 B | SRAM1+SRAM2 0x30000000 |
| .kdi1_eth_net_data | eth_net context and snapshot | 4 B object alignment; section must be power-of-two sized and naturally aligned for an MPU region | AXI SRAM sub-region granted to eth_net via task slots R11-R15 |

WP5 does not edit the platform linker script.

## 8. Integration requests

- IR-WP5-01: eth_net is unprivileged. ETH MAC registers and GPIOB are in platform MPU R7 (Priv RW / Unpriv None), and SRAM1+SRAM2 DMA memory is R5 (Priv RW / Unpriv None). The target port binding needs a WP1 privileged gateway or an MPU grant.
- IR-WP5-02: map .kdi1_eth_dma_desc and .kdi1_eth_dma_buf into SRAM1_2. The platform script already has .eth_dma_desc and .eth_dma_buf; WP1 decides whether to add the WP5 names or have WP5 adopt the platform names.
- IR-WP5-03: place .kdi1_eth_net_data in an MPU-aligned AXI sub-region granted through eth_net task slots R11-R15. Snapshot readers (service/monitor) need read access to it.
- IR-WP5-04: confirm WP1 asserts PB0 low before eth_net runs, or export the assert time.
- IR-WP5-05: confirm ownership of ETH clocks and the SYSCFG RMII selection.

## 9. Contract issues

| ID | Issue | Status against contracts v1.2 |
|---|---|---|
| KC-01 | osal_critical_enter/exit ineffective from unprivileged tasks | CLOSED: removed from public osal.h in v1.1; WP5 uses none |
| KC-04 | unbounded waits | CLOSED for WP5: no OSAL_WAIT_FOREVER, snapshot retry bounded to 3, MDIO waits bounded |
| KC-06 | QM check-in API | CLOSED: supervision_checkin_qm used |
| KC-09 | payload bound | CLOSED: ETH_IF_MAX_PAYLOAD 1472; boundary test at 1472 (UNSUPPORTED) and 1473 (PARAM) |
| CI-WP5-03 | v1.0 stubs incompatible with v1.1 headers | CLOSED: current stubs copied; host fakes and shim removed; gate builds the contract osal and supervision stubs |
| CI-WP5-04 | eth_if.h says role/MDIO calls go "via eth_net queue/request", but exposes synchronous calls and no queue API | OPEN, informational: Phase A applies directly; Phase B adds an internal request queue |
| CI-WP5-05 | eth_if.h comment calls T6.2 the "minimum PHY reset pulse/wait time"; SNLS654D T6.2 is the 1 ms post-reset wait, the pulse width is T6.1 720 ns | OPEN, comment only; WP5 uses both figures separately |

Contracts v1.2 is the frozen baseline. It is additive on v1.1, so the v1.1 closures above stand. eth_if.h is unchanged from v1.1; osal.h, supervision_if.h and the stubs changed in v1.2. WP5 copies were re-copied from v1.2 and match the lead folder and the v1.2 manifest (contracts/CONTRACTS_VERSION.md).

## 10. Deviations

See docs/deviations.md (DEV-501..DEV-503; DEV-504 retired).

## 11. UNVERIFIED

- All target hardware behaviour: PHY reset, strap latching, link, MDIO timing, INT_N.
- PB0 open-drain and R22 values are taken from the rev D schematic statement relayed by the hardware lead; not checked against the schematic file.
- SVC_ETH_POLL_PERIOD_MS = 100 against the QM 1000 ms deadline (SUPERVISION_QM_DEADLINE_MS).
- MDIO divider: if eth_hclk is 200 MHz, CR = 0100 gives about 1.96 MHz (RM0468 Rev 3 ETH_MACMDIOAR); not locked.
- Whether the board straps the PHY as managed, which matters for Leader standby after reset.
- WP1 assert ordering for PB0 (IR-WP5-04).

## 12. Phase B changes

### 12.1 Privileged BSP hooks (assumption pending Lead ruling on IR-WP5-01..05)

eth_net is an unprivileged task that touches only its own buffers (.kdi1_eth_net_data). All ETH MAC/DMA register access, MDIO, GPIOB access (PB0, PB1 INT_N flag) and DMA descriptor/buffer memory access in SRAM1+SRAM2 goes through include/eth_bsp_if.h:
- mdio_read, mdio_write: Clause-22 MDIO, bounded by the binding.
- phy_reset_assert, phy_reset_release, phy_reset_is_released (optional readback).
- tick_ms.
- mac_read, mac_write: ETH registers by offset from ETH base 0x40028000 (RM0468 Rev 3).
- dma_desc_write, dma_desc_read, dma_desc_addr, dma_buf_addr: DMA memory in SRAM1+SRAM2.
- int_flag_take: returns and clears the EXTI1 flag.

The WP1 SVC binding implements these hooks later. WP5 does not edit WP1 files, MPU config or clock code, and does not assume who owns the ETH clocks or RMII selection. The binding owns the MDIO divider.

### 12.2 PB0 release

If phy_reset_is_released is bound: when PB0 is already high at reset_start, WP1 released it before eth_net ran; WP5 does not re-assert and waits DP83TC812_POST_RESET_WAIT_MS (2 ms, >= T6.2 1 ms, SNLS654D) from that observation. While asserted, if the readback shows released, WP1 released PB0; WP5 starts the T6.2 wait from the observation. If still low after DP83TC812_RESET_LOW_MIN_MS (2 ms, covers T6.1 720 ns and the 1 us pin-table figure, SNLS654D), WP5 releases through the hook (open-drain BSRR set, R22 pulls high; KDI-1 rev D schematic, hardware lead). If the readback is NULL, WP5 keeps the Phase A sequence. The low time before a WP1 release is WP1's responsibility (IR-WP5-04). UNVERIFIED on hardware.

### 12.3 Bring-up sequence (svc_eth_step)

Reset state machine, then once READY: PHY ID check (0x2000/0xA271), default role Follower (0x1834 bit 14 cleared), MISR1 link-change interrupt enable, MAC configure. On PHY ID mismatch the mismatch is recorded in the snapshot and link/MAC steps are skipped. Then each step: INT_N handling, link poll (BMSR read twice), MAC bus-error poll, request processing, snapshot publish, supervision_checkin_qm.

### 12.4 INT_N

svc_eth_int_isr() sets a flag only. The step also takes the BSP EXTI flag. On a flag, MISR1 is read (status clears on read, SNLS654D Section 8.2.7) and the link is polled in task context.

### 12.5 Request marshalling

eth_if_set_role, eth_if_phy_read_reg and eth_if_phy_read_mmd (service task) validate arguments, lock a static client mutex (bounded SVC_ETH_CLIENT_LOCK_MS 50 ms), drain any stale response from the 1-deep static response queue, assign a monotonic req_id (s_next_id, 0 skipped on wrap), post the request with that id to the static request queue (depth 4) and poll the response queue (WP5-01). A response whose req_id differs from the request id is a late response from an earlier timed-out request and is discarded. The wait is bounded by SVC_ETH_REQUEST_TIMEOUT_MS (250 ms) and by SVC_ETH_RESPONSE_MAX_POLLS (300) receives; on timeout the client returns ETH_IF_ERR_MDIO_TIMEOUT and leaves no state behind, so a late response can never wedge the path: it is either drained by the next request or discarded by id mismatch. eth_net posts {req_id, status, value} for every executed request; if the response queue still holds an older response, the older one is dropped and the newest posted. The PENDING/DONE/ABANDONED slot and the completion semaphore are removed. No critical sections, no OSAL_WAIT_FOREVER. On the single-threaded host the contract osal stub cannot block, so a host-test hook runs the eth_net request processing while the client waits. Tests: test_wp5_01_late_response (late result after timeout dropped and next request succeeds; stale reply injected while waiting is discarded and the own reply is returned), test_wp5_budget_and_poll_limit (poll limit).

### 12.6 MAC/DMA

eth_mac_configure: soft reset (ETH_DMAMR SWR, bounded poll ETH_MAC_SWR_POLL_LIMIT 10000, RM0468 Rev 3: SWR clears when reset completes), build descriptors (RX: RDES0 buffer address, RDES3 OWN bit 31 | BUF1V bit 24; TX: buffer address, OWN clear), program DMAMR DA set / TXPR clear (ES0491 2.24.4), MTLTXQOMR TSF and TXQEN = 10, DMACRXCR RBSZ 1536, ring lengths TX 3 and RX 7 (count - 1, RM0468 Rev 3 ETH_DMACTXRLR), list addresses, RX tail pointer one past the last RX descriptor, RXIWTR legality (ES0491 2.24.8), MACCR ARPEN cleared (ES0491 2.24.11). SR/ST are not set: DMA is not started because v1 is link bring-up only and lwIP is not started. Bus error: DMACSR FBE bit 12 set leads to soft reset, descriptor rebuild, reconfigure and bus_error_count increment (ES0491 2.24.2).

Descriptor and buffer storage stays defined in drv_eth_mac.c in .kdi1_eth_dma_desc / .kdi1_eth_dma_buf for placement; eth_mac_*_storage() return their addresses for the privileged binding without accessing the memory.

## 13. Final review fixes

### 13.1 WP5-02 snapshot and INT flag

Link up/down counters are updated in s_ctx by poll_link and copied into the inactive snapshot slot only by snapshot_publish, which writes the whole slot, executes a DMB, switches s_snap_active and executes a DMB. eth_if_get_snapshot reads the index, DMB, copies the slot, DMB, and re-checks index and sequence. On Cortex-M7 the DMB is `dmb` inline assembly; on the host it is __sync_synchronize. s_snap_active and s_int_flag are volatile uint32_t. svc_eth_int_isr stores 1. handle_interrupt takes the flag with __sync_lock_test_and_set(&s_int_flag, 0u) BEFORE reading MISR1, so an interrupt that arrives during the MISR1 read sets the flag again and is handled on the next step. Test: test_wp5_02_int_during_misr.

### 13.2 WP5-04 MDIO time bound (KC-18)

Per-call cap in include/eth_bsp_if.h, UNVERIFIED until the MDIO divider and eth_hclk are cited by the WP1 binding:
- IEEE 802.3 clause 22 management frame: 64 MDC bits including the 32-bit preamble. Clause 45 MMD access: 2 frames.
- RM0468 Rev 3 Table 571 / ETH_MACMDIOAR CR[3:0]: with bit 11 clear the suggested CSR ranges keep MDC at about 1.0 to 2.5 MHz. Worst case used: MDC 1.0 MHz, 1 us per bit.
- Clause 22 frame = 64 x 1 us = 64 us. Clause 45 access = 2 x 64 us = 128 us.
- Margin x1.5: 192 us, rounded up to ETH_BSP_MDIO_OP_TIMEOUT_US = 200 us per MDIO hook call. The binding must fail the call if its busy wait exceeds this.

svc_eth_step MDIO budget: every MDIO hook call goes through budget_mdio_read/budget_mdio_write, which count against SVC_ETH_STEP_MDIO_BUDGET = 32 calls per step. Once the budget is spent, further calls fail without bus access and mdio_budget_hits increments.
Worst-case MDIO calls per step: bring-up 12 (PHY ID 2 clause-22 reads, role read 4 + role write 4, MISR1 enable read + write 2), INT_N MISR1 read 1, link poll 2 BMSR reads, 4 queued requests x 4 calls (MMD access) = 16. Total 31 <= 32.
Worst-case MDIO time per step = 32 x 200 us = 6.4 ms.
Soft-reset poll: ETH_MAC_SWR_POLL_LIMIT = 10000 MAC register reads through mac_read, not MDIO. Each read is a single bus access; its duration is not bounded by a cited figure, so the soft-reset poll time is UNVERIFIED on target. Even at an assumed 1 us per poll it is 10 ms; the bound must be confirmed by measurement at bring-up.
Worst-case step (bring-up path, including soft-reset poll) is therefore 6.4 ms MDIO plus the soft-reset poll and descriptor setup, well under 200 ms and the 1000 ms QM deadline, provided the soft-reset poll stays bounded as above (UNVERIFIED on target). Reset waits (2 ms) are tick-based state transitions, not blocking waits inside a step. Test: test_wp5_04_mdio_budget, test_wp5_budget_and_poll_limit.

### 13.3 WP5-03 / WP5-05 gate

scripts/build_host.sh passes --deviations docs/deviations.md to the FR-12 checker under --strict-fr12, asserts 100.00% line, "Taken at least once" branch and condition outcomes per module and fails when the condition line is missing, builds and tests the host and Cortex-M7 targets for KDI1_BOARD_REV_D=0 and 1 (WP5 has no REV_D-dependent code), and honours KDI1_TOOLS, KDI1_CI and KDI1_HEAVY_SH.

### 13.4 Open bring-up conditions

- Primary-PDF citation of TI SNLS654D (reset timing, MISR1).
- Primary-PDF citation of ES0491 Rev 9 (2.24.2, 2.24.4, 2.24.8, 2.24.11).
- Primary-PDF citation of RM0468 Rev 3 (ETH offsets, ETH_MACMDIOAR divider, GPIOB_BSRR).
- MDIO divider and eth_hclk, which make the 200 us per-call cap and the step bound verified.

## 14. Bounded loops

Every loop in the WP5 production sources, with its bound mutants and the test that kills each
mutant or the reason a surviving mutant is equivalent, is listed in [bounded_loops.md](bounded_loops.md).
