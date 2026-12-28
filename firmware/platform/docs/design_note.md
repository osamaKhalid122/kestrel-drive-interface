# KDI-1 WP1 Platform Firmware — Design Note (Phase 2, Rev 3)

**Baseline:** Architecture v1.5 | Contracts v1.2 (17/17 files verified against manifest; all v1.0/v1.1 CONTRACT ISSUE logs closed)
**Target MCU:** STM32H723VGT6 (Cortex-M7, 16-region MPU, FreeRTOS-MPU, 400 MHz VOS1, PLL2Q 80 MHz FDCAN, HSI48 USB)

---

## 1. Memory Map & MPU Architecture (RM0468 Rev 3, PM0253, ARMv7-M B3.5.5)

### 1.1 Static Regions (`R0..R9`, `src/bsp_mpu.c`)
- **R0**: Background 4 GB guard (`0x00000000`, No Access, XN, Strongly-ordered) — traps NULL-pointer dereferences (unused ITCM removed per WP1-05).
- **R1**: Unprivileged Flash 1 MB (`0x08000000`, RO all, Exec, Normal WT-NWA, `SRD=0x80` excluding Sector 7 `FLASH_CFG`).
- **R2**: Privileged Flash 32 KB (`0x08000000`, Priv RO, Exec, Normal WT-NWA).
- **R3**: Privileged DTCM 16 KB (`0x20000000`, Priv RW, XN, Normal NC Shareable: `.msp_stack` 4 KB at bottom + `.privileged_data` 11 KB + `.kdi1_supervision_priv` 1 KB).
- **R4**: AXI SRAM 320 KB (`0x24000000`, 512 KB `SRD=0xE0`, Priv RW, XN, Normal WB-WA).
- **R5 (IR-WP5-02)**: ETH DMA SRAM1+SRAM2 32 KB (`0x30000000`, Priv RW, XN, Normal Non-Cacheable Shareable `TEX=1 C=0 B=0 S=1`, PM0253 Table 91). Unprivileged `eth_net` never touches SRAM1/2 directly.
- **R6**: USB CDC SRAM4 16 KB (`0x38000000`, Priv RW, XN, Normal Non-Cacheable Shareable `TEX=1 C=0 B=0 S=1`).
- **R7**: Peripherals 512 MB (`0x40000000`, Priv RW, XN, Shareable Device `TEX=0 C=0 B=1 S=1`). Enforces privileged-only access to `GPIOD`, `GPIOE`, `GPIOB`, `ETH MAC`, `IWDG1`, `RCC`, `SYSCFG`.
- **R8 (WP1-05)**: Sector 7 `FLASH_CFG` 128 KB (`0x080E0000`, Priv RO, XN, Normal WT-NWA).
- **R9 (Lead `ask-2zuzoa`)**: `.kdi1_supervision_priv` 1 KB (`0x20003C00`, `Normal NC Shareable XN`). Programmed `AP=BSP_MPU_AP_PRIV_RW` (`0b001`) pre-seal; `bsp_mpu_seal_supervision_priv_regs()` switches `R9` to `AP=BSP_MPU_AP_PRIV_RO` (`0b101`, PM0253 Table 93) using the ARMv7-M B3.5.5 barrier sequence (`DSB -> RNR/RBAR/RASR -> DSB+ISB`).

### 1.2 Per-Task Dynamic Regions (`R10..R14`, `src/bsp_mpu_tasks.c`)
- **`safety_ctrl` (prio 6)**: `R10` stack 2 KB (`0x20004800`, separated from `.privileged_data` by 2 KB unmapped guard gap `0x20004000..0x200047FF`), `R11` private data 2 KB, `R12` `.safety_snapshot` 512 B RW, `R13` `.mon_verdict_queue` 512 B RO.
- **`can_inv` (prio 5, Lead ask-ufvzbz)**: `R10` stack 2 KB (`0x20006800`), `R11` data 2 KB (`0x20007000`), `R12` `0x4000A000` 8 KB `SRD=0x06` (`AP=FULL_ACCESS`, `XN=1`, Shareable Device — covers `FDCAN1` `0x4000A000..0x4000A3FF` + `CAN Message RAM` low 5 KB `0x4000AC00..0x4000BFFF`; disables SR1 `FDCAN2` `0x4000A400` and SR2 `CAN CCU` `0x4000A800`), `R13` snapshot RO 512 B (`0x20006400`), `R14` `0x4000C000` 8 KB `SRD=0xE0` (`AP=FULL_ACCESS`, `XN=1`, Shareable Device — covers `CAN Message RAM` high 5 KB `0x4000C000..0x4000D3FF`; disables SR5 `FDCAN3` `0x4000D400` and SR6..7 Reserved). All addresses cited from RM0468 Rev 3 §2.3.2 Table 7 p.138. Zero exposed neighbours: `FDCAN2`, `CAN CCU`, `FDCAN3`, and `RCC` remain privileged-only via static `R7`.
- **Full 16-Region MPU Budget (PM0253 §4.2.1, `configTOTAL_MPU_REGIONS = 16`):** `R0..R9` = 10 static regions; `R10` = FreeRTOS `portSTACK_REGION`; `R11..R14` = up to 4 configurable `TaskParameters_t.xRegions[]` (`safety_ctrl`: 3, `can_inv`: 4, `monitor`: 3, `eth_net`: 1, `service`: 4); **`R15` is FREE on every task** (2 free on `safety_ctrl`/`monitor`, 4 free on `eth_net`, 1 free on `can_inv`/`service`). Requires 16-region ARM_CM7_MPU port with `portNUM_CONFIGURABLE_REGIONS >= 4` in `FreeRTOSConfig.h`.
- **`monitor` (prio 4)**: `R10` stack 2 KB (`0x20005800`), `R11` data 1 KB, `R12` `.mon_verdict_queue` 512 B RW, `R13` snapshot RO.
- **`eth_net` (prio 3, IR-WP5-01/03)**: `R10` stack 4 KB, `R11` `.kdi1_eth_net_data` 32 KB aligned AXI sub-region (`0x24000000`, Normal WB-WA). Zero direct access to ETH MAC, GPIOB, or SRAM1/2.
- **`service` (prio 2, AC-W1-02 / AC-W6-01)**: `R10` stack 2 KB, `R11` `.service_axi_buf` 8 KB aligned AXI sub-region (`0x24008000`), `R12` `USART2` 1 KB Device, `R13` snapshot RO, `R14` `.usb_cdc_buf` 1 KB aligned SRAM4 (`0x38000000`, Normal NC Shareable `TEX=1 C=0 B=0 S=1`).

---

## 2. Composition Root (`src/app_init.c`, `include/app_init_deps.h`)

Privileged pre-scheduler sole entry point (`app_init_run()`) enforcing frozen task priorities (`safety_ctrl=6`, `can_inv=5`, `monitor=4`, `eth_net=3`, `service=2`) and strict ordering:
1. Reject if `osal_scheduler_started()` is already `true`.
2. Create all 5 tasks statically via `osal_task_create_static()` (zero dynamic allocation).
3. Register the 3 safety tasks (`safety_ctrl`, `can_inv`, `monitor`) via `supervision_register_safety_task()`.
4. Bind each issued `supervision_handle_t` once before any task can execute.
5. Start the scheduler ONLY if all steps succeed; any failure leaves the scheduler stopped and IWDG unrefreshed (hardware `SAFE_OFF`).

`include/app_init_deps.h` declares the WP-specific bind/entry prototypes marked `PENDING-CONFIRM` for Lead reconciliation with WP2, WP4, and WP7 (note: WP2's `safety_ctrl_bind_supervision_handle` returns `safety_bind_status_t`, bridged cleanly in `src/wp1_wp2_integration.c`).

---

## 3. Privileged SVC Gateway Table (`include/bsp_svc.h`)

All raw `uint32_t` SVC IDs are range-checked at the untrusted boundary (WP1-08):

| SVC ID | Hex | Authorized Caller | Purpose |
|---|---|---|---|
| `BSP_SVC_ID_LV_OUTPUT_SET` | `0x10` | `safety_ctrl` only | PD3 `LV_EN` atomic `GPIOD->BSRR` |
| `BSP_SVC_ID_IWDG_REFRESH` | `0x11` | `safety_ctrl` only | `IWDG1_KR = 0xAAAA` |
| `BSP_SVC_ID_PD2_CAN_STB` | `0x12` | `can_inv` only | PD2 `CAN_STB` atomic `GPIOD->BSRR` |
| `BSP_SVC_ID_PD2_CAN_STB_GET` | `0x13` | `can_inv` only | Privileged `GPIOD->ODR` bit 2 readback |
| `BSP_SVC_ID_LED_SET` | `0x14` | `monitor` only | PE5/PE6 LEDs atomic `GPIOE->BSRR` (`bsp_led_set`) |
| `BSP_SVC_ID_STATUS_IN_GET` | `0x15` | Any registered task | PE2..PE4 read-only `GPIOE->IDR` (`bsp_status_in_get`) |
| `BSP_SVC_ID_RESET_REASON_GET` | `0x16` | Any registered task | Latched `RCC_RSR` readback (`bsp_reset_reason_get`) |
| `BSP_SVC_ID_SUPERVISION_CHECKIN_SAFETY` | `0x17` | WP7 privileged handler | Safety task check-in (passes caller + `in_isr`) |
| `BSP_SVC_ID_SUPERVISION_CHECKIN_QM` | `0x18` | WP7 privileged handler | QM task check-in (passes caller + `in_isr`) |
| `BSP_SVC_ID_FDCAN_SHUTDOWN` | `0x19` | `can_inv` / pre-scheduler | Privileged idempotent shutdown: clears NVIC ICER for `FDCAN1_IT0` (IRQ 19), `FDCAN1_IT1` (IRQ 21, RM0468 Table 154 p.733), `FDCAN_CAL` (IRQ 63, p.735), DSB/ISB, then clears `RCC_APB1HENR.FDCANEN` (bit 8, offset `0x0EC`, §8.7.45 Table 68 p.445) |
| `BSP_SVC_ID_ETH_MDIO_READ..INT_FLAG_TAKE` | `0x20..0x29` | `eth_net` only | Privileged `eth_bsp_if.h` hooks (IR-WP5-01) |
| `BSP_SVC_ID_LV_OUTPUT_VERIFY` | `0xCA` | `safety_ctrl` only | Privileged GPIO_SM_0 read-back of PD3 on GPIOD (`MODER3 == 01`, `OT3 == 0`, `PUPDR3 == 00`, `ODR3 == expected_on`); `arg0`: 0 = expected OFF, 1 = expected ON; returns `BSP_SVC_OK_TRUE` on match, `BSP_SVC_OK` on mismatch, `BSP_SVC_ERR_CALLER` if unauthorized, `BSP_SVC_ERR_BAD_ARG` if `arg0 > 1` (WP2-L6-01, Lead ask-nb5plu) |

**Reset Reason Access Choice (CI-703):** `bsp_reset_reason_t bsp_reset_reason_get(void)` uses the SVC getter `BSP_SVC_ID_RESET_REASON_GET` rather than an unprivileged-RO RAM copy because `RCC_RSR` is runtime-latched (cannot live in Flash `.rodata`), keeping it in `.privileged_data` preserves MPU Region slots and guarantees zero unprivileged write surface, and startup/diagnostic reads incur negligible O(1) overhead.

---

## 4. Verdict Queue, HSE CSS, Barriers, ETH (IR-WP5-01..05) & VBAT (AC-W3-02)

- **`bsp_verdict_q` (AC-W7-03):** Queues `supervision_verdict_t` (depth 4). Both `push` and `pop` reject non-canonical `pass_enc`. When full, an incoming FAIL (`pass_enc != SUPERVISION_PASS_ENC_TRUE` or `failed_safety_mask != 0`) overwrites the **oldest** entry; an incoming PASS is dropped.
- **HSE CSS (Lead `ask-2zuzoa`):** `bsp_clock_init_regs()` sets `RCC_CR.HSECSSON` (bit 19, RM0468 Rev 3 §8.7.2 p.364) after `HSERDY`. `bsp_clock_css_nmi_handler_regs()` checks `RCC_CIFR.HSECSSF` (bit 10, §8.7.23 p.402), immediately forces hardware `SAFE_OFF` (`PD3=LOW`, `PD2=HIGH`), clears `HSECSSF` via `RCC_CICR.HSECSSC` (bit 10, §8.7.24 p.404), and latches the fault with IWDG unrefreshed.
- **Barriers (`include/bsp_barrier.h`):** `bsp_dmb()`, `bsp_dsb()`, `bsp_isb()` inline wrappers (ARMv7-M §A3.7.3) for WP6 SPSC rings (WP6-01), WP3/WP7 seqlocks, and WP1.
- **IR-WP5-01..05 (`include/eth_bsp_if.h`, `include/bsp_eth.h`, `src/bsp_eth.c`):** Implements WP5's `eth_bsp_if.h` verbatim (sha256 `7c1d915766418970483c0a9bf6e5908eb6273a07484328f98e379e890972639d`). MDIO clock & timeout (WP5-04 / KC-18): from `bsp_clock.c` (HSE 25 MHz -> PLL1 400 MHz -> D1CPRE=/1 -> HPRE=/2, RM0468 Rev 3 §8.7.7 & Figure 58), `eth_hclk = rcc_hclk1 = 200 MHz`. `ETH_MACMDIOAR` programs `CR[3:0] = 0b0100` (`0x00000400u`, RM0468 Rev 3 §63.6.1 Table 571 p.2894 & §63.11.4 pp.3038–3040: `eth_hclk` 150–250 MHz -> CSR/102), yielding `MDC = 200 MHz / 102 = 1.960784 MHz` (within `1.0..2.5 MHz`, enforced by `_Static_assert` and host test). Busy-wait cap `BSP_ETH_MDIO_POLL_LIMIT = (ETH_BSP_MDIO_OP_TIMEOUT_US * 400) / 8 = 10000` iterations honors `ETH_BSP_MDIO_OP_TIMEOUT_US = 200 us` and returns `false` on timeout (**UNVERIFIED**: `BSP_ETH_MDIO_POLL_CYCLES_EST = 8` cycles/poll over AHB1 Device memory is unmeasured on STM32H723VGT6 silicon). PB0 (`ETH_PHY_RST_N`, open-drain, R22 10k pull-up) is asserted LOW at boot by `bsp_pins.c` and released only by WP5. `bsp_eth_clocks_and_rmii_init_regs()` enables `SYSCFGEN` (RM0468 §8.7.47 p.450), clears `ETH1MACEN|ETH1TXEN|ETH1RXEN` (§8.7.40 p.434), sets `SYSCFG_PMCR.EPIS = 0b100` RMII (§12.4.1 p.528), then enables ETH clocks. *Note:* RM0468 Rev 3 §12.4.1 (p.528) and §63.6.3 (p.2901) do not state the EPIS-vs-clock ordering in prose; WP1 applies the conservative clocks-off ordering.
- **AC-W3-02 (`include/bsp_vbat.h`, `src/bsp_vbat.c`):** Privileged pre-scheduler `bsp_vbat_hw_init_regs()` enables `ADC12EN`, `ADC3EN`, `TIM6EN`, `SYSCFGEN`, `GPIOAEN`, `GPIODEN`; configures & locks PA0 (analog), PA6 (Rev D analog), PD5 (Rev D input); sets `SYSCFG_ADC2ALT.ADC2_ROUT1` (RM0468 §12.4.10 p.538 & Table 223 p.979) and `ADC3_CCR.VREFEN` (§28.4.34 p.1054 & §28.7.2 p.1092); configures NVIC `ADC1_2` (IRQ 18) and `EXTI9_5` (IRQ 23, Table 154). Function name provisional pending WP3 `vbat_bsp_if.h` alignment.

---

## 5. Linked WP1 + WP2 Cortex-M7 `-O2 RELEASE` Footprint

| Variant | `.text` (B) | `.data` (B) | `.bss` (B) | Total (B) |
|---|---|---|---|---|
| Standalone WP1 (`REV_D=1, REV_E=1`) | 7,272 | 0 | 76,816 | 84,088 |
| Linked WP1+WP2 (`REV_D=0, REV_E=0`) | 8,456 | 64 | 77,204 | 85,724 |
| Linked WP1+WP2 (`REV_D=1, REV_E=0`) | 8,520 | 64 | 77,244 | 85,828 |
| Linked WP1+WP2 (`REV_D=1, REV_E=1`) | 8,520 | 64 | 77,244 | 85,828 |

---

## 6. Unverified / Open Bring-Up Items
- All register writes, MPU fault trapping, CSS NMI latency, MDIO poll bound (`BSP_ETH_MDIO_POLL_LIMIT = 10000`), `BSP_CLK_POLL_TIMEOUT = 100000`, and IWDG LSI timeout tolerance are **UNVERIFIED** on real STM32H723VGT6 silicon.
- `BSP_VBAT_IRQ_PRIO_ENCODED = 0x50` is provisional until `FreeRTOSConfig.h` `configLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY` is frozen.
- `include/app_init_deps.h` prototypes are `PENDING-CONFIRM` for WP2/WP4/WP7 reconciliation; `bsp_vbat_hw_init_regs()` is provisional pending WP3 `vbat_bsp_if.h`.
- Shared WP8 CI gate retrofit into `scripts/build_host.sh` pending WP8 call line.

## Phase 2 Consolidated Delta (WP1-P2-01..10, Option A, WP3 VBAT, Systemic Init Order)

### Verified RM0468 Rev 3 Citations (WP1-P2-10 & Table 7 Check)
- **ETH MDC Clock (`bsp_eth.h`, `bsp_eth.c`):** `eth_hclk = rcc_hclk1 = 200 MHz` (RM0468 Rev 3 Fig. 58 p.344, Sec 8.7.7 RCC_D1CFGR p.373, Sec 8.7.40 RCC_AHB1ENR p.434). `ETH_MACMDIOAR CR[3:0] = 0b0100` (CSR/102, `0x00000400u`) yields `MDC = 1,960,784 Hz` (`1.961 MHz`, within `1.0-2.5 MHz`, RM0468 Rev 3 Sec 63.6.1 Table 571 p.2894, Sec 63.11.4 pp.3038-3039).
- **FDCAN Peripherals (RM0468 Rev 3 Table 7 p.138 — Table 7 begins on p.137; FDCAN1/2/CCU/MsgRAM/FDCAN3 rows sit on p.138):**
  - `FDCAN1`: `0x4000A000-0x4000A3FF` (1 KB) -> `can_inv` R12.
  - `FDCAN2`: `0x4000A400-0x4000A7FF` (1 KB) -> Privileged-only (R7).
  - `CAN CCU`: `0x4000A800-0x4000ABFF` (1 KB) -> Privileged-only (R7).
  - `CAN RX Message RAM`: `0x4000AC00-0x4000ACFF` (256 B) -> Privileged-only (R7).
  - `CAN TX Message RAM`: `0x4000AD00-0x4000AD3F` (64 B, 64 B aligned) -> `can_inv` R14.
  - Rest of Message RAM (`0x4000AD40-0x4000D3FF`) & `FDCAN3` (`0x4000D400-0x4000D7FF`) -> Privileged-only (R7).

### 16-Region MPU Budget (R15 Free on All 5 Tasks)
- **Static R0..R9 (10 regions):** R0 4 GB No-Access guard, R1 1 MB Flash App RO (SRD=0x80 excludes Sector 7), R2 32 KB Flash Priv RO, R3 16 KB DTCM Priv RW, R4 512 KB AXI Priv RW (SRD=0xE0), R5 32 KB SRAM1/2 ETH DMA Priv RW NC, R6 16 KB SRAM4 USB Priv RW NC, R7 512 MB Peripherals Priv RW Device XN, R8 128 KB Sector 7 FLASH_CFG Priv RO XN, **R9 1 KB `.kdi1_supervision_priv` @ `0x20003C00`** (Priv RW pre-seal, sealed Priv RO by `app_init_run()` after bind and before scheduler start).
- **Per-Task R10..R14 (R15 FREE on all 5 tasks):**
  - `safety_ctrl` (4): R10 Stack 2 KB, R11 Data 2 KB, R12 Snapshot 512 B RW, R13 Verdict Q 512 B RO.
  - `can_inv` (5): R10 Stack 2 KB, R11 Data 2 KB, R12 FDCAN1 1 KB (`0x4000A000`), R13 Snapshot 512 B RO, R14 TX MsgRAM 64 B (`0x4000AD00`).
  - `monitor` (5): R10 Stack 2 KB, R11 Data 1 KB, R12 Verdict Q 512 B RW, R13 Snapshot 512 B RO, **R14 `.kdi1_vbat_state` 512 B RW (`0x20009C00`, aligned 512 B, RW ONLY for `monitor` + privileged ISR)**.
  - `eth_net` (2): R10 Stack 4 KB, R11 `.kdi1_eth_net_data` 32 KB AXI.
  - `service` (5): R10 Stack 2 KB, R11 `.service_axi_buf` 8 KB AXI, R12 USART2 1 KB, R13 Snapshot 512 B RO, R14 `.usb_cdc_buf` 1 KB SRAM4 NC.

### Systemic Single-Caller Pre-Scheduler Init Order (`app_init_run`)
Every WP init entry point has **EXACTLY ONE** production caller, inside `app_init_run()` (verified by M7 ELF `objdump -d` call-site gate):
1. `safety_ctrl_init()` (WP2)
2. `vbat_init()` + `drv_adc_init()` (WP3; after privileged `bsp_vbat_hw_init_regs()` sets `vbat_bsp_prestart_check() == true`)
3. `can_inv_init(cfg, crc_ok)` (WP4 Option A: owns `drv_fdcan_hw_init()` and fault latch; failure does NOT block scheduler — CAN stays latched, safety stays SAFE_OFF)
4. `svc_eth_init()` (WP5 QM)
5. `service_port_init()` + `service_cmds_register_all()` (WP6 QM)
6. `supervision_init()` (WP7 safety — failure aborts before scheduler)
7. Create all 5 static FreeRTOS-MPU tasks (failure aborts)
8. Register 3 safety tasks with supervision (failure aborts)
9. Bind all 3 supervision handles (failure aborts)
10. Seal MPU R9 `.kdi1_supervision_priv` Priv RW -> Priv RO (failure aborts, SAFE_OFF)
11. Start scheduler (`app_init_platform_start_scheduler()`)

---

## Ruling L-26: FreeRTOS-Kernel V11.3.3 MPUv2 Port Integration, SVC Coexistence, R12 Closure & Linker Symbols

### 1. Vendored FreeRTOS-Kernel V11.3.3 Reference Pin (R1)
FreeRTOS-Kernel V11.3.3 (ARM_CM4_MPU / ARMv7-M 16-region MPUv2 port, MIT license headers preserved) is vendored read-only under `third_party/freertos/`: 34 vendored files (kernel sources, `include/`, the `ARM_CM4_MPU` port, `portable/Common/mpu_wrappers_v2.c` and `LICENSE.md`), each pinned by SHA-256 in `third_party/freertos/VENDOR.md` and verified on every build by `scripts/check_freertos_vendor.sh`. The reference files cited by this note are:
- `third_party/freertos/include/mpu_syscall_numbers.h` (`NUM_SYSTEM_CALLS = 70`, line 103)
- `third_party/freertos/portable/GCC/ARM_CM4_MPU/portmacro.h` (`portSTACK_REGION = 11`, `portGENERAL_PERIPHERALS_REGION = 12`, `portUNPRIVILEGED_FLASH_REGION = 13`, `portPRIVILEGED_FLASH_REGION = 14`, `portPRIVILEGED_RAM_REGION = 15`, `portNUM_CONFIGURABLE_REGIONS = 11`, lines 183–191; `portSVC_START_SCHEDULER = 100` .. `portSVC_SYSTEM_CALL_EXIT = 103`, lines 263–266)
- `third_party/freertos/portable/GCC/ARM_CM4_MPU/port.c` (`vPortSVCHandler` lines 395–417, `vSVCHandler_C` lines 519–520, `configCHECK_HANDLER_INSTALLATION` lines 852–864, `xPortStartScheduler` lines 977–982, weak `vPortSetupTimerInterrupt` lines 1225–1234, `prvSetupMPU` lines 1285–1331)
- `third_party/freertos/portable/GCC/ARM_CM4_MPU/mpu_wrappers_v2_asm.c`

`include/FreeRTOSConfig.h` pins: `configUSE_MPU_WRAPPERS_V1 = 0`, `configENFORCE_SYSTEM_CALLS_FROM_KERNEL_ONLY = 1`, `configTOTAL_MPU_REGIONS = 16UL`, `configCHECK_HANDLER_INSTALLATION = 0`, `configENABLE_ERRATA_837070_WORKAROUND = 1`, `configSUPPORT_DYNAMIC_ALLOCATION = 0`, `configCPU_CLOCK_HZ = 400000000UL`, `configTICK_RATE_HZ = 1000UL`.

### 2. SVC Numbering & Coexistence Trampoline (R2)
All 21 KDI-1 BSP SVC IDs are relocated out of the FreeRTOS V11.3.3 range (`0..69` syscalls, `100..103` `portSVC_*`):
- `0xC0..0xC9`: safety/BSP services (`LV_OUTPUT_SET`, `IWDG_REFRESH`, `PD2_CAN_STB`, `PD2_CAN_STB_GET`, `LED_SET`, `STATUS_IN_GET`, `RESET_REASON_GET`, `SUPERVISION_CHECKIN_SAFETY`, `SUPERVISION_CHECKIN_QM`, `FDCAN_SHUTDOWN`), plus `0xCA` (`LV_OUTPUT_VERIFY`, WP2-L6-01).
- `0xD0..0xD9`: Ethernet MAC/MDIO/PHY/DMA services.
- Compile-time `_Static_assert`s in `src/bsp_svc.c` verify every ID against vendored `NUM_SYSTEM_CALLS` and `portSVC_SYSTEM_CALL_EXIT` with zero hand-typed kernel numbers.
- Vector 11 (`SVC_Handler`, `src/startup_phase1.c` -> strong `T` naked trampoline in `src/bsp_rtos_port.c`) reads the stacked PC's `SVC #imm` byte, preserves `r0-r3`, `r12`, and `LR` intact when routing `imm < NUM_SYSTEM_CALLS` or `portSVC_START_SCHEDULER <= imm <= portSVC_SYSTEM_CALL_EXIT` to `vPortSVCHandler`, and routes all other IDs to `bsp_svc_trap_dispatch()` which enforces P2-07 (EXC_RETURN bit-2 == 0 MSP/handler-mode reject -> `BSP_SVC_ERR_CALLER`) and rejects unknown/gap IDs (`70..99`, `104..0xBF`, `0xCB..0xCF`, `0xDA..0xFF`) with `BSP_SVC_ERR_BAD_ID`.

### 3. MPU Region Partitioning & Per-Task Slot Budget (R3)
Kernel-owned static regions (`src/bsp_mpu.c`, `PRIVDEFENA = 1`):
- **R13** (`portUNPRIVILEGED_FLASH_REGION`): `0x08000000`, 512 KB, `AP_RO_ALL`, XN=0 (excludes Sector 7 `FLASH_CFG` at `0x080E0000`).
- **R14** (`portPRIVILEGED_FLASH_REGION`): `0x08000000`, 32 KB, `AP_PRIV_RO`, XN=0 (privileged code, vectors, `SVC_Handler`, `vPortSetupTimerInterrupt`).
- **R15** (`portPRIVILEGED_RAM_REGION`): `0x20000000`, 16 KB, `AP_PRIV_RW`, XN=1, TEX=1/C=0/B=0/S=1 (covers `.msp_stack` + `.privileged_data` + `.kdi1_supervision_priv`).
- **R12** (`portGENERAL_PERIPHERALS_REGION`): **DISABLED** (`RASR = 0`) — see R4 below.
- **R11** (`portSTACK_REGION`): kernel-managed per-task stack.
- **R0..R10** (`portNUM_CONFIGURABLE_REGIONS = 11` slots, valid specifically with `configTOTAL_MPU_REGIONS = 16UL` — FreeRTOS default in `portmacro.h:104` is `8` — enforced by `_Static_assert`s in `src/bsp_mpu.c` and `src/bsp_mpu_tasks.c`): per-task configurable regions in `src/bsp_mpu_tasks.c` (all tasks verified `<= 11` slots via `_Static_assert`):
  - `safety_ctrl`: 3/11 slots (R0 data 4 KB, R1 verdict_q 512 B, R2 snapshot 1 KB).
  - `can_inv`: 4/11 slots (R0 data 4 KB, R1 FDCAN1 `0x4000A000` 1 KB, R2 snapshot RO 1 KB, R3 TX MsgRAM `0x4000AD00` 64 B; excludes CAN CCU `0x4000A800` & RX MsgRAM `0x4000AC00`).
  - `monitor`: 4/11 slots (R0 data 4 KB, R1 ADC1/2 `0x40022000` 1 KB, R2 snapshot RO 1 KB, R3 `.kdi1_vbat_state` `0x20009C00` 512 B — monitor-only).
  - `eth_net`: 1/11 slots (R0 AXI-SRAM `0x24000000` 32 KB).
  - `service`: 4/11 slots (R0 AXI-SRAM `0x24008000` 8 KB, R1 USART2 `0x40004400` 1 KB, R2 snapshot RO 1 KB, R3 SRAM4 `0x38000000` 1 KB).
  - `bsp_mpu_fill_freertos_regions()` exports each task's R0..R10 table into FreeRTOS `MemoryRegion_t` layout for `xTaskCreateRestrictedStatic()`.

### 4. Closing R12 Before First Task Executes (R4)
FreeRTOS `prvSetupMPU()` (`port.c:1319-1325`) programs R12 to `0x40000000..0x5FFFFFFF` (512 MB) unprivileged RW, which opens all STM32H7 on-chip peripherals (GPIOD, IWDG1, RCC, FDCAN1/2/3, CAN CCU, ETH, ADC) to every unprivileged task while the ARM Cortex-M Private Peripheral Bus (PPB, `0xE0000000+`: NVIC, SCB, MPU, SysTick) stays privileged. `xPortStartScheduler()` (`port.c:977-982`) calls weak `vPortSetupTimerInterrupt()` immediately after `prvSetupMPU()` while privileged with interrupts disabled and before the first task runs. WP1 provides a strong `T` `vPortSetupTimerInterrupt()` in `src/bsp_rtos_port.c` that writes `MPU->RNR = portGENERAL_PERIPHERALS_REGION (12)`, `MPU->RASR = 0`, `DSB`, `ISB`, and only then configures SysTick (`LOAD = 399999`, `VAL = 0`, `CTRL = 0x07`, matching `port.c:1225-1234` and PM0253 Rev 5 Sec 4.5.1).

### 5. Linker Symbols & Power-of-Two / Alignment Assertions (R5)
`linker/stm32h723vg.ld` defines all 10 FreeRTOS V11.3.3 MPUv2 linker symbols (`__FLASH_segment_start__/__end__`, `__privileged_functions_start__/__end__`, `__syscalls_flash_start__/__end__`, `__privileged_data_start__/__end__`, `__SRAM_segment_start__/__end__`) with `ASSERT`s proving power-of-two sizes and natural alignment (verified by negative link tests in `scripts/build_host.sh`), placing `.kdi1_supervision_priv` inside `__privileged_data_start__..__privileged_data_end__` (R15) and excluding Sector 7 `FLASH_CFG` (`0x080E0000`) from `__FLASH_segment_end__` (`0x08080000`).

### 6. UNVERIFIED Hardware Bring-Up Items
- **UNVERIFIED (silicon bring-up required):** STM32H723VG Cortex-M7 `SCB->CPUID` core revision (r0p1 vs r1p0+); `configENABLE_ERRATA_837070_WORKAROUND = 1` is enabled conservatively until target CPUID is read on hardware.
- **UNVERIFIED (silicon bring-up required):** Hardware MemManage fault confirmation that an unprivileged task attempting a direct write to `GPIOD->BSRR` (`0x58020C18`) or `IWDG1->KR` (`0x58004800`) faults after `vPortSetupTimerInterrupt()` disables R12.

## Bounded Loops & Mutation Verification

See [`docs/bounded_loops.md`](bounded_loops.md) for the complete catalogue of all 32 production loop constructs (exact `src/<file>.c:<line>` tokens, static bounds, and boundary-mutant verification results).
