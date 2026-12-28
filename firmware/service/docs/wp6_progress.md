# WP6 progress notes

- Review phase A fixes WP6-01..08 and AC-W6-01 implemented; contracts v1.2 copies match manifest (15 files OK; README/check.sh not copied).
- Shared-gate retrofit done earlier: source ci/scripts/kdi1_wp_gate.sh, kdi1_gate_install_cleanup, --dev-prefix DEV-6. Gate from /tmp exited 0 before the sanitizer stage landed.
- Negatives a-d: all exit 1 (log /tmp/wp6_neg.log).
- Now: KDI1_TEST_HOOKS gating via src/service_hooks_cfg.h (maps SERVICE_TEST_HOOKS / SERVICE_HOST_BOUNDED_LOOP; #error in RELEASE). service_init() single entry point added in src/service_task.c.
- 15:4x: allowlist re-keyed (cppcheck 143 documented / 0 undocumented on REV_D=0 in last log); last gate run was interrupted during cppcheck REV_D=1.
- Added Lead macro standard guards: RELEASE #error for KDI1_TEST_HOOKS, SERVICE_TEST_HOOKS, SERVICE_HOST_BOUNDED_LOOP in drv_uart.h, drv_usb_cdc.h, service_task.h, service_internal.h; hook declarations in service_internal.h moved inside the include guard. build_host.sh: TEST_HOOK_DEFINES negative-compile step + nm hook-symbol check on M7 RELEASE objects.
- negative_tests.sh cleanup now chmod u+w before rm (contracts copies are read-only).
- 16:5x: gate8 run interrupted inside shared gate; KC guard fixed to use ROOT_DIR. Next: rerun gate from /tmp, rerun negatives a-d, write manifest.
- 17:1x: seqlock bounded retry loop: added limit-1 success and never-stable timeout tests with attempt counter (test_seqlock_success_on_last_attempt, test_seqlock_never_stable_times_out). Mutants on copy: tries<1u killed (2 fails), LIMIT-1 killed (2), LIMIT+1 killed (1), <= killed (1). 63 tests pass.
- 18:xx: target-config cppcheck/clang-tidy added to build_host; reinit test kills :466 +1/<=; sha schedule bounds derived from sizeof(w) with static asserts (BL-SAN); bounded_loops.md updated. Next: full gate.
