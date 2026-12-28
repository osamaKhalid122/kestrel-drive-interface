# WP4 can_inv: bounded loops

Lead systemic ruling (ask-p4trig): every production loop, including fixed-depth and
array iteration, is listed here. Bound mutants are bound-1, bound+1 and `<` changed
to `<=`, run in /tmp copies on REV_D 0 and REV_D 1. A kill counts only when the Unity
binary fails an assertion, except where noted. Line numbers are the loop keyword in
this tree.

| Loop | Bound | bound-1 | bound+1 | `<=` | Killing test or proof |
|---|---|---|---|---|---|
| `src/drv_fdcan.c:92` `wait_init()` CCCR.INIT poll | `INIT_POLL_LIMIT` = 100000 | killed | killed | killed | limit-1 success: tests/test_can_inv_phase_a.c:1669 and :1683. Never follows: :1696. `< 1u` also killed. |
| `src/can_inv_core.c:267` `core_read_published()` seqlock | `CAN_INV_SEQLOCK_READ_RETRIES` = 8 | killed | killed | killed | :1724 success on the 8th attempt; :1737 never consistent, exactly 8 tries. `< 1u` also killed. |
| `src/can_inv_core.c:751` `can_inv_eeprom_get()` wait | caller `timeout_ms` | killed | killed | killed | :1756 response on delay call 19 of 20; :1769 no response, exactly 20 delay calls. `< 1u` also killed. |
| `src/can_inv_core.c:517` RX ISR drain | `n < CAN_INV_RX_QUEUE_DEPTH` (16) | killed | killed | killed | bound-1 killed by `test_drain_exactly_16_frames` (:1859). +1 and `<=` killed by `test_isr_drain_leaves_17th_pending` (:1894): after the first Rx FIFO acknowledge frees a slot, the host model pushes a 17th frame; one ISR must leave FIFO fill 1. The mutants take that frame, fill becomes 0. |
| `src/can_inv_core.c:548` cycle drain | `drained < CAN_INV_RX_QUEUE_DEPTH` (16) | killed | killed | killed | bound-1 killed by `test_drain_exactly_16_frames` (:1859). +1 and `<=` killed by `test_cycle_drain_leaves_17th_pending` (:1924): after the first queue receive frees a slot, the hook runs the RX ISR to enqueue a 17th frame; one cycle must leave queue count 1. The mutants receive it, count becomes 0. |
| `src/can_inv_codec.c:139` `codec_data_zero_from()` | `i < CAN_INV_DLC_CMD` (5), first = 1 | killed | killed | killed | `test_codec_zero_check_last_byte` (:1785): Disable with data[4] != 0 must be rejected (kills bound-1); Clear Faults with data[5] != 0 must stay allowed (kills bound+1 and `<=`). |
| `src/can_inv_bit_timing.c:43` timing-table lookup | `i < CAN_INV_TIMING_TABLE_COUNT`, `sizeof(s_timing_table)/sizeof(s_timing_table[0])`, `_Static_assert(== 4u)` | killed | NON-EQUIVALENT, sanitizer-killed (BL-SAN) | NON-EQUIVALENT, sanitizer-killed (BL-SAN) | bound-1 killed by `test_timing_table_values` (:81), last entry 1000000. +1 and `<=` read index 4 of `can_inv_bit_timing_t [4]`. Gate sanitizer stage, REV_D 0 and REV_D 1: `can_inv_bit_timing.c line 44, column 44: runtime error: index 4 out of bounds for type 'can_inv_bit_timing_t [4]'`. |
| `src/drv_fdcan.c:393` RX payload zero | `i < sizeof(out->data)/sizeof(out->data[0])`, `_Static_assert(== 8u)` | survived | NON-EQUIVALENT, sanitizer-killed (BL-SAN) | NON-EQUIVALENT, sanitizer-killed (BL-SAN) | bound-1 equivalent: proof below. +1 and `<=` write index 8 of `uint8_t [8]`. Gate sanitizer stage, REV_D 0 and REV_D 1: `drv_fdcan.c line 394, column 22: runtime error: index 8 out of bounds for type 'uint8_t [8]'`. |
| `src/can_inv_task.c:20` task loop | `for (;;)` | n/a | n/a | n/a | Infinite task loop. No numeric bound to mutate. |
| host stub fdcan_hw_host.c line 132 host TXBAR bit scan | `i < 32u` | survived | killed | killed | Host model only, not in the target image. +1 and `<=` killed by existing TX log counts. bound-1 skips bit 31. The driver writes TXBAR as `1uL << idx` for a TX FIFO index; the configured TX FIFO has 4 elements, so bit 31 is never set. Equivalent for this driver. |
| host stub fdcan_hw_host.c line 302 host TX log id count | `i < cap`, `cap = sizeof(s_tx_log)/sizeof(s_tx_log[0])` (64) | survived | survived | survived | Host model only, not production. The scan walks the array capacity and counts an entry only when `i < s_tx_log_count`. bound-1 skips index 63 only; no test fills the log to 64, and Unity survived on REV_D 0 and 1 with no crash. +1 and `<=` reach index 64, but `i < s_tx_log_count` is false because the count is capped at 64, so the element is not read. Sanitizer stage passed with no report and no segfault on REV_D 0 and 1. Not claimed equivalent. |

`src/fdcan_hw_stm32.c` has no loop.

## Equivalence proofs

### `src/drv_fdcan.c:393` bound-1

The loop at line 393 writes `out->data[i] = 0` while `i` is below `sizeof(out->data)/sizeof(out->data[0])`, which is 8. bound-1 writes `data[0]` through `data[6]` and leaves `data[7]` as the caller left it.

Line 408 is `out->data[7] = (uint8_t)((d1 >> 24) & 0xFFu);`. It is after the loop, still inside the same `if ((out != NULL) && ((s & RXF0S_F0FL_Msk) != 0u))` block that starts at line 384. Between the end of the loop (line 395) and line 408 the statements are straight-line assignments (lines 396-407). There is no `return`, `break`, `goto`, or branch that skips line 408. Line 408 therefore overwrites `data[7]` on every path that ran the loop, for every DLC. The value left by the zeroing loop is not observable, so bound-1 is equivalent. Unity did not kill it on REV_D 0 or REV_D 1, which matches the proof.

bound+1 and `<=` write `out->data[8]`. That is outside `uint8_t [8]`, undefined behaviour, even though the next struct member happens to be `extended`. They are NON-EQUIVALENT, sanitizer-killed (BL-SAN). REV_D 0 and REV_D 1, gate sanitizer stage: `drv_fdcan.c line 394, column 22: runtime error: index 8 out of bounds for type 'uint8_t [8]'`.

### `src/can_inv_bit_timing.c:43` bound+1 and `<=`

The bound is `CAN_INV_TIMING_TABLE_COUNT`, defined as `sizeof(s_timing_table) / sizeof(s_timing_table[0])`, with `_Static_assert(CAN_INV_TIMING_TABLE_COUNT == 4u)`. bound+1 and `<=` read `s_timing_table[4]`, outside `can_inv_bit_timing_t [4]`. NON-EQUIVALENT, sanitizer-killed (BL-SAN). REV_D 0 and REV_D 1, gate sanitizer stage: `can_inv_bit_timing.c line 44, column 44: runtime error: index 4 out of bounds for type 'can_inv_bit_timing_t [4]'`. bound-1 is killed by Unity `test_timing_table_values`.

## Test seams

- Host model `fdcan_host_cccr_read_count()` and the INIT-stuck model, from the previous loops delta.
- Host-test hooks `can_inv_test_seqlock_tear_left`, `can_inv_test_seqlock_tries`, `can_inv_test_seqlock_tries_clear`.
- Mid-drain hooks, host stubs only, behind the existing CAN_INV_HOST_TEST guard: `fdcan_host_set_rx_ack_hook()` fires after the Nth Rx FIFO 0 acknowledge; `wp4_stub_set_queue_recv_hook()` fires after the Nth successful queue receive. `fdcan_host_rx_fill()` and `wp4_stub_queue_count()` observe what is still pending.
