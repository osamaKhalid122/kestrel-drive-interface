# KDI-1 WP6 Service Port: design note (Rev 2, Phase B)

Status: Phase B. Contracts v1.2 (frozen baseline). All contract copies (7 headers, 8 stubs, README) match the v1.2 manifest. QM check-in uses `supervision_checkin_qm(SUPERVISION_QM_TASK_SERVICE, ...)`.
Product: Kestrel Drive Interface, board KDI-1. Target STM32H723VGT6, FreeRTOS-MPU, static allocation only.

Process note: the Lead asked for the framer and parser state machines to be written here BEFORE coding. The code was written first and this note was brought in line afterwards. The state machines below describe the implemented behaviour and are checked by the deterministic fuzz harness.

## 1. Scope and placement
- `service` task: priority 2, 768-word stack, QM, unprivileged.
- Modules: `drv_usb_cdc`, `drv_uart`, `service_port`, `service_cmds`, `service_sha256`, `service_task`.
- USB CDC buffers and their ring indices live in one object `s_usb_bufs` in `.usb_cdc_buf` (SRAM4, 0x38000000). M7 -O2 object: section `.usb_cdc_buf` = 0x800 bytes (2048), alignment 2**11, symbol `s_usb_bufs` 0x800 bytes. Both 512-byte rings (RX and TX) are retained; the TX ring is referenced by `drv_usb_cdc_write` and the host TX drain.
- Object layout: rx[512] + tx[512] + 6 atomic words (rx_head, rx_tail, tx_head, tx_tail, rx_overruns, connected; 24 bytes) + padding to 2048.

## 2. Public API surface
As frozen in `service_port_if.h` v1.2. WP6 adds no contract symbols.

## 3. SPSC rings (WP6-01, WP6-06)
- Every ring index and ISR-shared flag is C11 `_Atomic`. The consumer loads the producer's index with `memory_order_acquire`; the producer stores its own index with `memory_order_release`. GCC for Cortex-M7 lowers these to `dmb` (6 `dmb` in the USB object at -O2). No deviation was needed: cppcheck MISRA reports no finding on `_Atomic` in this code, so the volatile + `__DMB` fallback was not used.
- TX rings are circular (head/tail, one slot kept empty, capacity 511 of 512).
- RX overrun counters (USB and UART) increment on a full ring and saturate at UINT32_MAX.

## 4. Command set
`inv cmd` and `inv eeprom get` only. `inv eeprom set` replies `err: unknown command`, byte-identical to any unknown command (WP6-08, CD-04). Torque/velocity rejected (D5).
`service_port_register_cmd`: name must be 1..31 printable non-space ASCII (0x21..0x7E) followed by NUL within those 31 characters, else `SERVICE_PORT_ERR_PARAM` (WP6-05).

## 5. D7 unlock (Lead rulings, verbatim)
> SHA-256 in software, constant-time compare, a per-channel 5-fail/60 s lockout that survives reconnect and channel switch, erased config (all 0xFF, all 0x00 or a bad CRC) means no unlock, and per-channel exclusive unlock.

Implementation:
- SHA-256 in software (FIPS 180-4), raw token bytes, no salt. FIPS KATs: empty string, "abc", 448-bit two-block message.
- Constant-time compare over all 32 bytes, no early exit.
- Per-channel failure run. At 5 consecutive failures that channel is locked for 60 s. Lockout state is internal and is not cleared by USB disconnect/reconnect or by activity on the other channel. Attempts during lockout return `SERVICE_PORT_ERR_LOCKED` and do not extend it.
- `auth_fail_count` is the saturated aggregate (stops at UINT32_MAX).
- Config invalid (bad CRC, bad magic/version) or hash all 0xFF or all 0x00: unlock always fails.
- Exclusive unlock: one holder channel. `lv on` only on the holder within 5 s. A new unlock on the other channel takes the holder slot. Disconnect or session timeout clears it.
- Every failure is logged without token bytes (CD-10).
- 5 and 60 s are Lead choices, UNVERIFIED against system needs.

## 6. Session status (WP6-03)
- `service_port_get_session_status` reads a published snapshot through a seqlock: writer sets the sequence odd, copies, sets it even (release); reader loads the sequence (acquire), copies, reloads, accepts only if equal and even. Retries are bounded (8); if no stable copy is read it returns `SERVICE_PORT_ERR_IO`. No mutex.
- Before init it returns an error. The frozen v1.2 contract has no `SERVICE_PORT_ERR_STATE`, so `SERVICE_PORT_ERR_PARAM` is returned. Contract change needed if ERR_STATE is required.
- `service_session_status_t` is frozen and has no `lockout_active` field. Per-channel lockout state stays internal (AC-W6-01). Adding `lockout_active` needs a contract change.

## 7. Framer state machine (per channel) (WP6-04)
State per channel: `len`, `overflow`, `bad_char`, `prev_was_cr`.
For each byte b:
1. b == CR: `prev_was_cr = true`; terminate.
2. b == LF and `prev_was_cr`: `prev_was_cr = false`; do not terminate (LF of a CRLF, possibly split across packets).
3. b == LF otherwise: terminate.
4. otherwise: `prev_was_cr = false`. Space, tab or 0x21..0x7E is stored if `len < 127`, else `overflow = true`. Any other byte sets `bad_char = true`.
Terminate = dispatch the line, then reset `len`, `overflow`, `bad_char` (not `prev_was_cr`).
Overlong discard: while `overflow` is set, bytes are not stored; ANY terminator (CR, LF, or the CR of a CRLF) ends the discard and replies `err: line too long`.
Disconnect resets the channel framer.

## 8. Parser (WP6-04)
- Tokenize on space and tab. Keywords and arguments are case-sensitive lowercase ASCII; comparisons are exact.
- Numeric arguments: unsigned decimal only. Reject empty, sign, `0x`, leading zeros except "0", and any non-digit (trailing garbage). Reject if the value would exceed UINT32_MAX. `atoi`, `strtol`, `sscanf` are not used (CERT ERR34-C); the gate source has none.
- Whitespace between tokens is a separator, so a trailing space at end of line is not part of the argument.

## 9. Fuzzing
`tests/fuzz_service.c`, run by `scripts/build_host.sh` for both board revisions: fixed seed 0x6B444931, 20000 framer iterations of random chunks on both channels, oracle is an independent reference framer compared against `rx_lines_count`; plus 5000 hostile numeric-argument cases.

## 10. MPU region (AC-W6-01)
- `service_task_get_usb_mpu_region` publishes base, size, RW, XN, and attributes TEX=001, C=0, B=0, S=1 (Normal, Non-cacheable, Shareable). The Lead cites RM0468/PM0253 for this encoding; I have not checked those pages, so the citation is UNVERIFIED here.
- Size conflict: AC-W6-01 says 1 KB, but the same ruling puts the ring indices in the region next to the buffers. Two 512-byte rings already fill 1024 bytes, so the region is 2048 bytes, aligned to 2048. Lead decision needed.
- WP1 owns programming the region (AC-W1-02). WP6 does not edit WP1.

## 11. UNVERIFIED
| Item | Why |
|---|---|
| D6 session timeout 30000 ms | CD-07 |
| Lockout 5 failures / 60 s | Lead choice |
| MPU attribute citation RM0468/PM0253 | pages not checked |
| Target USB/USART ISR drivers | host ring model only; target ISR wiring not written |
| USART3 line format | not specified |

## Bounded wait/poll loops (Lead systemic ruling ask-bvzqpk)

WP6 has one bounded retry loop that waits for an external condition: the seqlock read in `service_port_get_session_status` (src/service_port.c:635), bound `SERVICE_SEQLOCK_MAX_RETRIES` = 8 (src/service_internal.h). Failure result when no stable snapshot is read: `SERVICE_PORT_ERR_IO`.

| Loop | Bound | Limit-1 success test | Never-arrives test | Bound mutants killed (copy) |
|---|---|---|---|---|
| service_port.c:635 seqlock retry | 8 attempts | test_seqlock_success_on_last_attempt (reads 1..7 torn, read 8 stable -> OK, 8 attempts) | test_seqlock_never_stable_times_out (every read torn -> ERR_IO, exactly 8 attempts) | `tries < 1u`, `LIMIT - 1`, `LIMIT + 1`, `<` -> `<=` |

All other loops in src/ are bounded by data length (string NUL, line length, ring occupancy, SHA-256 block schedule) and do not wait for an event. `sp_channel_write` (service_port.c:243) breaks as soon as a driver write accepts 0 bytes, so it never waits for TX space. `service_task.c:100` `for (;;)` is the task main loop, not a wait.

Loop bounds and mutant results: see [bounded_loops.md](bounded_loops.md).
