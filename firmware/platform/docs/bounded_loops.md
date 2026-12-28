# KDI-1 WP1 Platform — Bounded Loops & Mutation Verification

Every `for`, `while`, and `do` statement across all production translation units (`src/*.c`, all host and Cortex-M7 target configurations) is catalogued below with its exact `src/<file>.c:<line>` token, static upper bound, and boundary-mutant verification status (`bound-1`, `bound+1`, `< -> <=`).

## 1. Host-Test-Exercised Production Loops (L1–L16)

| ID | Location | Function | Bound | `bound-1` Mutant | `bound+1` / `< -> <=` Mutants | Verification |
|---|---|---|---|---|---|---|
| L1 | `src/app_init.c:72` | `app_init_run` | `APP_INIT_TASK_COUNT` (5) | **KILLED** (`test_app_init_order_and_failure_paths`) | **KILLED** (bounds / task count check) | Unity host suite |
| L2 | `src/app_init.c:87` | `app_init_run` | `3u` (init phases) | **KILLED** (`test_app_init_order_and_failure_paths`) | **KILLED** (extra phase call fails order check) | Unity host suite |
| L3 | `src/bsp_clock.c:93` | `poll_reg_bits` | `BSP_CLK_POLL_TIMEOUT` (100000u) | **KILLED** (timeout boundary poll test) | **KILLED** (exact poll-count timeout assertion) | Unity host suite |
| L4 | `src/bsp_eth.c:130` | `bsp_eth_mdio_wait_idle` | `BSP_ETH_MDIO_POLL_LIMIT` (1000u) | **KILLED** (`test_bounded_poll_loops_iwdg_mdio_snapshot`) | **KILLED** (exact poll-count assertion) | Unity host suite |
| L5 | `src/bsp_iwdg.c:21` | `iwdg_wait_sr_clear` | `BSP_IWDG_SR_POLL_TIMEOUT` (10000u) | **KILLED** (`test_bounded_poll_loops_iwdg_mdio_snapshot`) | **KILLED** (exact poll-count assertion) | Unity host suite |
| L6 | `src/bsp_mpu.c:188` | `bsp_mpu_validate_table` | `count` (<= 16 static MPU regions) | **KILLED** (`test_platform_phase1`: last-entry invalidation) | **KILLED** (plain Unity: `test_platform_phase1`) | Unity host suite |
| L7 | `src/bsp_mpu.c:228` | `bsp_mpu_apply_table` | `BSP_MPU_TOTAL_REGIONS` (16u) | **KILLED** (`test_platform_phase1`: verifies region 15 cleared) | **KILLED** (out-of-range region index check) | Unity host suite |
| L8 | `src/bsp_mpu.c:236` | `bsp_mpu_apply_table` | `count` (<= 16) | **KILLED** (`test_platform_phase1`: checks last programmed region) | **KILLED** (plain Unity: `test_platform_phase1`) | Unity host suite |
| L9 | `src/bsp_mpu_tasks.c:121` | `bsp_mpu_validate_task_region_set` | `count` (<= `BSP_MPU_TASK_SLOT_COUNT`) | **KILLED** (`test_mpu_task_region_tables`: last region invalidation) | **KILLED** (plain Unity: `test_mpu_tasks_axi_subregions`) | Unity host suite |
| L10 | `src/bsp_mpu_tasks.c:170` | `bsp_mpu_validate_all_task_regions` | `BSP_TASK_ID_COUNT` (5u) | **KILLED** (`test_mpu_task_region_tables`: `bsp_mpu_tasks_test_get_validated_mask() == 0x1Fu`) | **KILLED** (`t == BSP_TASK_ID_COUNT` returns NULL table -> `false`) | Unity host suite (WP1-CD-01 fix) |
| L11 | `src/bsp_mpu_tasks.c:190` | `bsp_mpu_fill_freertos_regions` | `n` (task region count) | **KILLED** (`test_mpu_task_region_tables`: checks `fr_regs[3]`) | **KILLED** (plain Unity: `fr_regs[4]` `0xAA` sentinel with `max_entries=4u`) | Unity host suite |
| L12 | `src/bsp_mpu_tasks.c:203` | `bsp_mpu_fill_freertos_regions` | `max_entries` (`BSP_MPU_TASK_SLOT_COUNT`) | **KILLED** (`test_mpu_task_region_tables`: pre-fills `fr_regs` with `0xAA`, asserts last slot `fr_regs[BSP_MPU_TASK_SLOT_COUNT - 1u]` zeroed) | **KILLED** (plain Unity: `fr_regs[4]` `0xAA` sentinel with `max_entries=4u`) | Unity host suite (WP1-CD-01 fix) |
| L13 | `src/bsp_selftest.c:50` | `bsp_selftest_crc32_update` | `len` | **KILLED** (`test_selftest_and_config_block`: IEEE 802.3 CRC32 `"123456789"` == `0xCBF43926`) | **KILLED** (plain Unity: CRC32 mismatch) | Unity host suite |
| L14 | `src/bsp_selftest.c:52` | `bsp_selftest_crc32_update` | `8u` (bits/byte) | **KILLED** (CRC32 vector mismatch) | **KILLED** (CRC32 vector mismatch) | Unity host suite |
| L15 | `src/bsp_selftest.c:98` | `bsp_selftest_ram_march_c` | `word_count` | **KILLED** (`test_selftest_and_config_block`: `bsp_selftest_test_inject_ram_fail_at(true, 3u)` on 4-word buffer) | **KILLED** (plain Unity: `ram5` with `word_count=4u` & fault injected at idx `4u` must return `true`) | Unity host suite (WP1-CD-01 fix) |
| L16 | `src/bsp_verdict_q.c:227` | `bsp_verdict_snapshot_read` | `max_retries` | **KILLED** (`test_bounded_poll_loops_iwdg_mdio_snapshot`) | **KILLED** (exact retry count assertion) | Unity host suite |

## 2. Host Macro No-Ops & Target-Only Startup / Fault Loops

| Location | Construct | Bound / Termination | Rationale |
|---|---|---|---|
| `src/bsp_mpu.c:225` | `KDI1_MPU_DSB()` (`do { } while (0)` on host; `__asm("dsb")` on target) | Single-iteration idiom (`0`) | Equivalence-trivial host macro wrapper in `bsp_mpu_init_regs`; target expands to single `dsb` instruction (no loop). |
| `src/bsp_mpu.c:245` | `KDI1_MPU_DSB()` (`do { } while (0)` on host; `__asm("dsb")` on target) | Single-iteration idiom (`0`) | Equivalence-trivial host macro wrapper in `bsp_mpu_init_regs`; target expands to single `dsb` instruction (no loop). |
| `src/bsp_mpu.c:246` | `KDI1_MPU_ISB()` (`do { } while (0)` on host; `__asm("isb")` on target) | Single-iteration idiom (`0`) | Equivalence-trivial host macro wrapper in `bsp_mpu_init_regs`; target expands to single `isb` instruction (no loop). |
| `src/bsp_mpu.c:274` | `KDI1_MPU_DSB()` (`do { } while (0)` on host; `__asm("dsb")` on target) | Single-iteration idiom (`0`) | Equivalence-trivial host macro wrapper in `bsp_mpu_seal_supervision_priv_regs`; target expands to single `dsb` instruction (no loop). |
| `src/bsp_mpu.c:278` | `KDI1_MPU_DSB()` (`do { } while (0)` on host; `__asm("dsb")` on target) | Single-iteration idiom (`0`) | Equivalence-trivial host macro wrapper in `bsp_mpu_seal_supervision_priv_regs`; target expands to single `dsb` instruction (no loop). |
| `src/bsp_mpu.c:279` | `KDI1_MPU_ISB()` (`do { } while (0)` on host; `__asm("isb")` on target) | Single-iteration idiom (`0`) | Equivalence-trivial host macro wrapper in `bsp_mpu_seal_supervision_priv_regs`; target expands to single `isb` instruction (no loop). |
| `src/osal_freertos_mpu.c:121` | `for (;;) { __asm volatile ("nop"); }` | Intentional fail-safe halt | Target-only unprivileged critical-section fault trap after `bkpt #0`; never returns; system recovers via IWDG1 reset. |
| `src/startup_phase1.c:29` | `for (;;) { __asm volatile ("nop"); }` | Intentional fail-safe halt | Weak default `vPortSVCHandler` stub (overridden when FreeRTOS `port.c` links); prevents fall-through. |
| `src/startup_phase1.c:37` | `for (;;) { __asm volatile ("wfi"); }` | Intentional fail-safe idle | Weak default `wp1_wp2_app_start` stub; prevents return from `Reset_Handler`. |
| `src/startup_phase1.c:44` | `for (;;) { __asm volatile ("nop"); }` | Intentional fail-safe halt | `Default_Handler` for unhandled Cortex-M7 exceptions; prevents fall-through until IWDG1 reset. |
| `src/startup_phase1.c:52` | `while ((uintptr_t)dtcm_p < (uintptr_t)&kdi1_ld_dtcm_zero_end)` | Linker-bounded DTCM size (128 KiB, 16384 x 64-bit words) | ECC DTCM zeroing in `Reset_Handler`; `__dtcm_zero_start__ <= __dtcm_zero_end__` enforced by `linker/stm32h723vg.ld`. |
| `src/startup_phase1.c:65` | `while ((uintptr_t)dst < (uintptr_t)&kdi1_ld_edata)` | Linker-bounded `.data` section size | `.data` copy from Flash (`_sidata`) to RAM (`_sdata.._edata`) in `Reset_Handler`. |
| `src/startup_phase1.c:72` | `while ((uintptr_t)dst < (uintptr_t)&kdi1_ld_ebss)` | Linker-bounded `.bss` section size | `.bss` zeroing (`_sbss.._ebss`) in `Reset_Handler`. |
| `src/startup_phase1.c:86` | `for (;;) { __asm volatile ("wfi"); }` | Intentional fail-safe halt | Post-`Reset_Handler` trap if boot init fails or `wp1_wp2_app_start` returns; IWDG1 resets MCU. |
| `src/startup_phase1.c:123` | `for (size_t i = 0u; i < n; i++)` | Caller-supplied `n` | Target-only freestanding `memset` required by `-nostdlib` Cortex-M7 link. |
| `src/startup_phase1.c:133` | `for (size_t i = 0u; i < n; i++)` | Caller-supplied `n` | Target-only freestanding `memcpy` required by `-nostdlib` Cortex-M7 link. |
