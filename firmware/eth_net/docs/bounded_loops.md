# WP5 eth_net: loop tests (all production loops)

Lead systemic rule (ask-p4trig): EVERY loop in production code is covered, including fixed-depth
and array iteration. For each loop the bound mutated by -1 and +1, and `<` swapped with `<=`
(or `>=` with `>`), must be killed, or the survivor is recorded here as equivalent with the reason.
Line numbers are for this _wip tree (eth_net_loops2). Mutants were run on /tmp copies with
BUILD_PROFILE_DEBUG and KDI1_BOARD_REV_D = 0 and 1; both gave the same result in every case.

Production sources checked: src/svc_eth.c, src/drv_eth_mac.c, src/drv_dp83tc812.c (no loop),
src/eth_hw_port.h and include/*.h (no loop).

| Loop | Bound | Mutants | Result |
|---|---|---|---|
| `src/drv_eth_mac.c:82` `mac_soft_reset()` SWR poll | `ETH_MAC_SWR_POLL_LIMIT` = 10000 | LIMIT-1, LIMIT+1, `<`->`<=` | all killed: tests/test_eth_net_phase_a.c test_bounded_swr_poll_limit_minus_one_success, test_bounded_swr_poll_never_clears |
| `src/svc_eth.c:462` `eth_if_get_snapshot()` retry | `SVC_ETH_SNAPSHOT_MAX_TRIES` = 3 | LIMIT-1, LIMIT+1, `<`->`<=` | all killed: test_bounded_snapshot_limit_minus_one_success, test_bounded_snapshot_never_stable |
| `src/svc_eth.c:529` `client_request()` response poll | `SVC_ETH_RESPONSE_MAX_POLLS` = 300 | LIMIT-1, LIMIT+1, `<`->`<=` | all killed: test_bounded_response_poll_limit_minus_one_success, test_bounded_response_poll_never_arrives |
| `src/svc_eth.c:529` loop, time bound at line 548 of `src/svc_eth.c` | `SVC_ETH_REQUEST_TIMEOUT_MS` = 250 | LIMIT-1, LIMIT+1, `>=`->`>` | all killed: test_bounded_response_time_limit_minus_one_success, test_bounded_response_time_never_arrives |
| `src/svc_eth.c:318` `process_requests()` request-queue drain | `SVC_ETH_REQUEST_QUEUE_DEPTH` = 4 | DEPTH-1, `< 1u` | killed by test_wp5_l01_full_request_queue_drained_in_order (:1132) and test_wp5_l01_request_drain_capped_at_depth (:1184) |
| same | same | DEPTH+1, `<`->`<=` | killed by test_wp5_l01_request_drain_capped_at_depth (:1184) |
| `src/svc_eth.c:488` `drain_responses()` response drain | `SVC_ETH_RESPONSE_QUEUE_DEPTH` = 1 | DEPTH-1 (`< 0u`) | killed at build: `-Werror=type-limits`, comparison always false |
| same | same | DEPTH+1, `<`->`<=` | killed by test_response_drain_leaves_response_posted_during_drain (tests/test_eth_net_phase_a.c line 1246), REV_D 0 and 1 (see below) |
| `src/svc_eth.c:187` `svc_eth_init()` snapshot slot init | `SVC_ETH_SNAPSHOT_SLOT_COUNT` = `sizeof(s_snap)/sizeof(s_snap[0])` = 2, `_Static_assert` == 2 | SLOT_COUNT-1 | SURVIVED, equivalent (see below) |
| same | same | SLOT_COUNT+1, `<`->`<=` | SURVIVED in Unity; NON-EQUIVALENT, sanitizer-killed (BL-SAN) (see below) |
| `src/drv_eth_mac.c:54` RX descriptor build | `ETH_MAC_RX_DESC_COUNT` = 8 | COUNT-1 | killed by test_mac_phase_b |
| same | same | COUNT+1, `<`->`<=` | killed: the extra index 8 fails the descriptor access, init fails; test_mac, test_coverage_edges, test_bounded_swr_poll_limit_minus_one_success |
| `src/drv_eth_mac.c:64` TX descriptor build | `ETH_MAC_TX_DESC_COUNT` = 4 | COUNT-1 | killed by test_mac_phase_b (asserts every TX descriptor buffer address, :556) |
| same | same | COUNT+1, `<`->`<=` | killed: extra index 4 fails the descriptor access; same tests as RX +1 |

The `for (;;)` eth_net task loop at `src/svc_eth.c:437` has no bound, so no bound mutant applies; it is listed because the structural check requires every loop.

## New tests (WP5-L-01)

- tests/test_eth_net_phase_a.c:1132 `test_wp5_l01_full_request_queue_drained_in_order`: four READ_REG
  requests for registers 0x10..0x13 are queued through the client path with eth_net not pumped, so
  each client call times out and leaves its request queued; a fifth request is refused (queue full).
  One `svc_eth_step()` must read each of the four registers exactly once, in the order 0x10, 0x11,
  0x12, 0x13 (MDIO read log added to the test model `model_read`), and the next step reads none of them.
  Counts are literals (4, 1, 0).
- tests/test_eth_net_phase_a.c:1184 `test_wp5_l01_request_drain_capped_at_depth`: same full queue; the
  MDIO read hook queues a fifth request (READ_REG reg 0) while the first request is being executed.
  The step must not serve it (reg 0 not read in that step); the next step serves it.
- tests/test_eth_net_phase_a.c:556: asserts the buffer address and control word of all 4 TX descriptors.



## Response drain `src/svc_eth.c:488`: DEPTH+1 and `<=` now killed

The interleaving is possible by design: the client runs in the service task (docs/design_note.md,
request path) and calls `drain_responses()` from `client_request()` (`src/svc_eth.c` line 516); eth_net
posts responses from `execute_request()` (`src/svc_eth.c` line 306-309), called from `svc_eth_step()`
(`src/svc_eth.c` line 351) in the eth_net task. So eth_net can post a late response between two receives.

Test-only hook (approved production-TU hook pattern): `svc_eth_test_after_drain_recv(recv_no)`
(`src/svc_eth.c` line 365-367) is called after every receive in the drain loop, on both the empty and the
non-empty path. It is compiled only with `ETH_NET_HOST_TEST`, which has the `BUILD_PROFILE_RELEASE`
`#error` guard at the top of `src/svc_eth.c` and is the define declared in `ci/hook_defines/eth_net.txt`.
The M7 -O2 RELEASE objects are byte-identical per section to `_wip/eth_net_loops`, REV_D 0 and 1.

- tests/test_eth_net_phase_a.c line 1246 `test_response_drain_leaves_response_posted_during_drain`:
  one stale response (id 0x5A5A) is queued first. The client request runs with eth_net not pumped and the
  tick frozen. After the drain's first receive (the last allowed iteration, depth 1) the hook posts a late
  response with stale id 0x1234. On the first wait poll the test tries to post the matching reply
  (id 41, status `ETH_IF_ERR_BUS_ERROR`). That post fails only if the stale response is still in the
  1-deep queue. Assertions: the drain made 1 receive, the matching reply was not posted, the client
  returns `ETH_IF_ERR_MDIO_TIMEOUT`, and the wait ran 300 polls (the stale response was discarded by id
  mismatch, `src/svc_eth.c` line 547). There is no queue counter or discard counter in the code, so the
  failed post is the queue-occupancy observation.
  DEPTH+1 and `<=`: the extra iteration takes the injected response, the matching reply is posted, and
  the client returns `ETH_IF_ERR_BUS_ERROR`: FAIL "Expected 3 Was 5" on REV_D 0 and 1.
- tests/test_eth_net_phase_a.c line 1283 `test_response_drain_empty_queue_stops_at_first_receive`:
  empty queue; the first receive fails and the loop breaks. A late stale response posted right after that
  receive stays queued, checked the same way. The +1 and `<=` mutants are not killed by this test, because
  the `break` on an empty receive ends the loop whatever the bound; it documents the empty-queue path.
- DEPTH-1 (`< 0u`): killed at build, `-Werror=type-limits`.

## Snapshot slot init `src/svc_eth.c:187`

Design fix: the bound is now `SVC_ETH_SNAPSHOT_SLOT_COUNT`, derived from the array as
`(uint32_t)(sizeof(s_snap) / sizeof(s_snap[0]))` (`src/svc_eth.c` line 53), with
`_Static_assert((sizeof(s_snap) / sizeof(s_snap[0])) == 2u)` (`src/svc_eth.c` line 54) against the
double-buffer slot count 2, which `snapshot_publish()` relies on (`next` is 0 or 1). The literal 2 in the
loop is gone, so the bound cannot drift from the array. The M7 -O2 RELEASE object of `svc_eth.c` is
byte-identical per section to `_wip/eth_net_loops` (the compiler folds the sizeof expression to 2).

- SLOT_COUNT-1: EQUIVALENT. Every value written is the static zero-init value (`ETH_LINK_DOWN` = 0,
  `ETH_ROLE_FOLLOWER` = 0, false = 0, integers 0), so on the first init slot 1 is already correct. On a
  later `svc_eth_init()` call, slot 1 may hold old data, but init sets `s_snap_active = 0`, and
  `snapshot_publish()` copies the whole active slot into the inactive slot (`*dst = *cur`) before
  switching to it, so slot 1 is fully rewritten before any reader can see it. Survives Unity and the
  sanitizer stage on REV_D 0 and 1.
- SLOT_COUNT+1 and `<= SLOT_COUNT`: NON-EQUIVALENT, sanitizer-killed (BL-SAN).
  Lead rule BL-SAN accepts a bound mutant that is killed only by the mandatory sanitizer stage when
  four conditions hold. All four hold here:
  - (1) sizeof bound of the same array plus `_Static_assert`: the bound is `SVC_ETH_SNAPSHOT_SLOT_COUNT`
    = `(uint32_t)(sizeof(s_snap) / sizeof(s_snap[0]))` (`src/svc_eth.c` line 53), with
    `_Static_assert((sizeof(s_snap) / sizeof(s_snap[0])) == 2u)` (`src/svc_eth.c` line 54).
  - (2) OOB-only effect: both mutants run the same iterations i = 0 and i = 1 as the original and add
    only i = 2, which writes `s_snap[2]`, one element past `s_snap[2]` (`src/svc_eth.c` line 51).
    That write is undefined behaviour in ISO C and is the only difference from the original.
  - (3) Fail-closed sanitizer stage covering the TU: `ci/scripts/kdi1_sanitizer_stage.py` compiles every
    production `src/**/*.c` except `*_target.c`, including `src/svc_eth.c`, with
    `-fsanitize=address,undefined -fno-sanitize-recover=all`, and the gate fails on any sanitizer
    report or non-zero exit.
  - (4) Recorded, with the sanitizer message from a real run on this tree (REV_D 0; the stage does not
    vary with REV_D):
    - Gate sanitizer stage (ASan+UBSan), SLOT_COUNT+1 and `<=`: FAIL,
      `src/svc_eth.c` line 188: `runtime error: index 2 out of bounds for type 'eth_snapshot_t [2]'`.
    - Same stage built with ASan only, both mutants: FAIL,
      `AddressSanitizer: global-buffer-overflow`, "0 bytes after global variable 's_snap'".
    - Unmutated tree: PASS, 30 tests, no ASan/UBSan report.
    - Unity without sanitizers: both mutants pass all 30 tests on REV_D 0 and 1.
  - Why no Unity kill: `s_snap` and the objects after it are static in `src/svc_eth.c`. A test cannot
    place a canary next to it or read those objects without another change in `src/svc_eth.c`, and any
    such check would depend on the linker layout. Through the public API the overrun is not visible:
    the objects it covers on the host layout are reset right after the loop (`src/svc_eth.c` line 199-201).

## Earlier test model changes (from eth_net_loops)

- tests/fakes/eth_bsp_fake.c/.h: `eth_bsp_fake_swr_delay_reads`, `eth_bsp_fake_dmamr_read_count`.
- RELEASE `#error` guard for ETH_NET_HOST_TEST in src/svc_eth.c, tests/fakes/eth_bsp_fake.c and tests/test_eth_net_phase_a.c.

No production behaviour changed. Nothing here is verified on target hardware.
