# WP3 vbat: bounded-loop inventory and mutant results

Tree: kdi1/_wip/vbat_loops, cut from _wip/vbat_D01. Lead rulings ask-p4trig (every production loop), ask-funtjn (WP3-L-01..L-04) and BL-SAN (sanitizer-killed OOB bound mutants).
Every for/while/do in each production TU is listed once, with the line of the loop keyword. The structural gate checks these entries across host and target configs, REV_D 0 and 1.
Mutants were built on copies with plain gcc -O0 (no sanitizer), KDI1_TEST_HOOKS, and run with both test binaries. "Killed" means a Unity test failed. REV_D=0 and REV_D=1 gave the same result unless noted. Sanitizer runs used gcc -O1 -fsanitize=address,undefined -fno-sanitize-recover=all, the flags of the gate sanitizer stage.

| # | Loop | Bound | Boundary tests | bound-1 | bound+1 | < to <= |
|---:|---|---|---|---|---|---|
| 1 | `src/drv_adc_run.c:33` poll_bits() register poll | DRV_ADC_POLL_LIMIT = 1000000u (include/drv_adc.h:152, loop counts, UNVERIFIED) | tests/test_drv_adc_run.c:312 value == 1000000; :317 ready on poll read 999999 succeeds; :323 ready on read 1000000 (last iteration) succeeds; :329 ready on read 1000001 fails, TIM6 not started; :335 never ready fails | KILLED (:323) | KILLED (:329) | KILLED (:329) |
| 2 | `src/drv_adc_run.c:165` ADC2 EOS wait after ADC1 EOS | DRV_ADC2_EOS_WAIT_LIMIT = 2000u (include/drv_adc.h:150, UNVERIFIED) | tests/test_drv_adc_run.c:277 value; :281 eos_after 1999 accepted; :286 eos_after 2001 (last read in loop) accepted; :291 eos_after 2002 rejected; :297 never arrives rejected (WP3-D-01, closed) | KILLED | KILLED | KILLED |
| 3 | `src/drv_adc_hw_target.c:25` drv_adc_hw_delay_us() delay loop, target-only | n starts at us*100 (saturated at UINT32_MAX when us > UINT32_MAX/100), decremented to 0: exactly n iterations | Not host-testable: this TU is compiled only for Cortex-M7 and is not linked into host tests (host uses tests/fake_adc_hw.c). On-target bring-up item: measure the delay on silicon; timing is UNVERIFIED (comment at :21-22). | N/A (target-only) | N/A | N/A |
| 4 | `src/vbat_core.c:88` read_cal() seqlock retry | VBAT_SEQLOCK_MAX_TRIES = 4u (src/vbat_internal.h:28) | tests/test_vbat.c:838 value == 4, 3 torn reads then clean succeeds, 4 torn reads fails NOT_READY | KILLED | KILLED | KILLED |
| 5 | `src/vbat_core.c:166` vbat_crc32() byte loop | len (caller length) | tests/test_vbat.c:219 CRC-32 KAT 0xCBF43926 over "123456789"; :913 non-zero tail bytes | KILLED | KILLED | KILLED |
| 6 | `src/vbat_core.c:169` vbat_crc32() bit loop | 8u bits per byte | tests/test_vbat.c:219 CRC-32 KAT | KILLED | KILLED | KILLED |
| 7 | `src/vbat_core.c:239` cfg_crc_ok() copy of unlock_token_hash | VBAT_CFG_HASH_COPY_LEN = sizeof(unlock_token_hash); _Static_assert == 32u and == offsetof(rsvd1) - offsetof(unlock_token_hash) | tests/test_vbat.c:913 unlock_token_hash[31] = 0x5A, valid CRC accepted, flipped byte rejected | KILLED, plain Unity (:913) | NON-EQUIVALENT, sanitizer-killed (BL-SAN) | NON-EQUIVALENT, sanitizer-killed (BL-SAN) |
| 8 | `src/vbat_core.c:242` cfg_crc_ok() copy of rsvd1 | VBAT_CFG_RSVD1_COPY_LEN = sizeof(rsvd1); _Static_assert == 8u and == offsetof(crc32) - offsetof(rsvd1) | tests/test_vbat.c:913 rsvd1[7] = 0xC3, valid CRC accepted, flipped byte rejected | KILLED, plain Unity (:913) | NON-EQUIVALENT, sanitizer-killed (BL-SAN) | NON-EQUIVALENT, sanitizer-killed (BL-SAN) |
| 9 | `src/vbat_core.c:433` vbat_if_get_mv() seqlock retry | VBAT_SEQLOCK_MAX_TRIES = 4u | tests/test_vbat.c:852 3 torn succeeds, 4 torn returns false | KILLED | KILLED | KILLED |
| 10 | `src/vbat_core.c:462` vbat_telemetry_get() telemetry seqlock retry | VBAT_SEQLOCK_MAX_TRIES = 4u | tests/test_vbat.c:866 3 torn OK and valid, 4 torn NOT_READY | KILLED | KILLED | KILLED |
| 11 | `src/vbat_core.c:480` vbat_telemetry_get() safety stamp seqlock retry | VBAT_SEQLOCK_MAX_TRIES = 4u | tests/test_vbat.c:878 3 torn OK and valid, 4 torn OK with valid=false | KILLED | KILLED | KILLED |
| 12 | `src/vbat_core.c:617` read_revd() seqlock retry (REV_D=1 only) | VBAT_SEQLOCK_MAX_TRIES = 4u | tests/test_vbat.c:893 3 torn available, 4 torn not available; same via ov_fault_if_active | KILLED (REV_D=1) | KILLED (REV_D=1) | KILLED (REV_D=1) |

Loop 12 is compiled only when KDI1_BOARD_REV_D != 0. On REV_D=0 the loop is not in the binary, so its mutants cannot be killed there; they are killed on REV_D=1.

## BL-SAN records

Loop 7 `src/vbat_core.c:239`, bound+1 and <= : NON-EQUIVALENT, sanitizer-killed (BL-SAN).
- (1) The bound is VBAT_CFG_HASH_COPY_LEN = sizeof(unlock_token_hash), with _Static_assert(... == 32u) at src/vbat_core.c line 208. The destination offset is VBAT_CFG_HASH_OFF = offsetof(unlock_token_hash), and raw has offsetof(crc32) bytes.
- (2) Clobber analysis. The extra iteration i = 32 reads cfg->unlock_token_hash[32], one past the array member. UBSan reports this read. The same iteration writes raw[VBAT_CFG_HASH_OFF + 32].
  - VBAT_CFG_HASH_OFF is offsetof(unlock_token_hash) = 0x14 = 20, so the write goes to raw[52].
  - raw[52] is inside raw, whose size is offsetof(crc32) = 60. It is the slot of the serialised rsvd1[0], because the rsvd1 copy starts at VBAT_CFG_RSVD1_OFF = offsetof(rsvd1) = 0x34 = 52.
  - Overwrite proof: the next statement is the rsvd1 copy loop (src/vbat_core.c line 242). Its first iteration i = 0 writes raw[VBAT_CFG_RSVD1_OFF + 0] = raw[52] = cfg->rsvd1[0]. Nothing between the two loops reads raw, and there is no branch or return between them, so this holds on every path through cfg_crc_ok.
  - The extra write stores cfg->unlock_token_hash[32]. That byte is rsvd1[0] itself, because rsvd1 directly follows unlock_token_hash. Either way, the value is replaced before raw is used.
  - raw is first used after both loops, in vbat_crc32(raw, sizeof(raw)). So raw[0..59] at CRC time is identical with and without the extra iteration, for every input.
  - The only effect that differs from the unmutated code is the out-of-bounds read of the array member. BL-SAN condition (2) holds.
  - Static asserts that keep the proof valid: offsetof(unlock_token_hash) + sizeof(unlock_token_hash) == offsetof(rsvd1) (src/vbat_core.c line 212), and offsetof(crc32) == 60 (line 220).
- (3) The gate sanitizer stage compiles every src/**/*.c except *_target.c with -fsanitize=address,undefined -fno-sanitize-recover=all and fails on any sanitizer report (ci/scripts/kdi1_sanitizer_stage.py). It covers vbat_core.c.
- (4) Sanitizer message, REV_D 0 and 1: `src/vbat_core.c line 240:60: runtime error: index 32 out of bounds for type 'uint8_t [32]'`. Plain Unity: survived.

Loop 8 `src/vbat_core.c:242`, bound+1 and <= : NON-EQUIVALENT, sanitizer-killed (BL-SAN).
- (1) The bound is VBAT_CFG_RSVD1_COPY_LEN = sizeof(rsvd1), with _Static_assert(... == 8u) at src/vbat_core.c line 210. The destination offset is VBAT_CFG_RSVD1_OFF = offsetof(rsvd1).
- (2) Clobber analysis. The extra iteration i = 8 reads cfg->rsvd1[8], one past the array member. That byte is the first byte of crc32, still inside the struct. UBSan reports this read.
  - The same iteration writes raw[VBAT_CFG_RSVD1_OFF + 8] = raw[52 + 8] = raw[60].
  - raw has offsetof(crc32) = 60 bytes, indices 0..59. So raw[60] is one past the end of raw. It is not a field or byte of raw, and it is not in bounds.
  - Nothing writes raw afterwards: the next statement is the return, which reads raw[0..59] through vbat_crc32(raw, sizeof(raw)). The CRC never reads index 60.
  - No in-bounds byte of raw changes, so the CRC result is identical for every input.
  - The only effects that differ are the out-of-bounds read of rsvd1[8] and the out-of-bounds write one past raw. BL-SAN condition (2) holds. There is no in-bounds clobbered byte for a Unity test to observe, and a host-only guard byte is rejected by BL-SAN.
  - Static asserts that keep this valid: offsetof(rsvd1) + sizeof(rsvd1) == offsetof(crc32) (src/vbat_core.c line 216), offsetof(crc32) == 60 (line 220), and offsetof(crc32) + sizeof(crc32) == sizeof(bsp_flash_cfg_block_t) (line 222).
- (3) As for loop 7.
- (4) Sanitizer message, REV_D 0 and 1: `src/vbat_core.c line 243:49: runtime error: index 8 out of bounds for type 'uint8_t [8]'`. Plain Unity: survived.

No host-only guard byte or layout change is used.

## Equivalence proof

src/drv_adc_run.c line 206 removing scan.adc_ok = false (Review D01_rm_timeout_adc_ok, equivalent).
- scan.vrefint_raw is set to 0u at :174 and is only written when ADC2 EOS is set (:201-204). When ADC2 EOS is absent, the else branch at :205-207 runs and vrefint_raw stays 0u.
- vbat_on_scan reads scan->adc_ok only where it guards vbat_scale_vdda_mv(..., scan->vrefint_raw, ...). That function returns false whenever vrefint_raw == 0u (src/vbat_scale.c line 15).
- So the scan is treated as invalid whether or not adc_ok is cleared. The assignment is kept as the explicit fail-safe.

## Host-only test seams

- Counted tear hooks (WP3-L-03) replace the old 0/infinite race hooks: vbat_test_set_tear_safety/tel/cal/revd(n) tear exactly the next n consistent-read attempts of that seqlock. They are compiled only under KDI1_TEST_HOOKS or VBAT_TEST_HOOKS, both rejected by #error in BUILD_PROFILE_RELEASE.
- Nothing here is verified on target hardware.
