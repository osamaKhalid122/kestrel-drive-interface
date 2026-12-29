# KDI-1 shared WP gate - usage (Lead ask-54txai)

File: `ci/scripts/kdi1_wp_gate.sh`. Every WP `scripts/build_host.sh` calls it.

## Call line in a WP build_host.sh

```bash
CI_GATE="${KDI1_CI:-${ROOT_DIR}/../ci}/scripts/kdi1_wp_gate.sh"
# shellcheck source=/dev/null
source "${CI_GATE}"
kdi1_gate_install_cleanup "${ROOT_DIR}/out_host"   # trap 'rm -rf out_host' EXIT

# ... build, tests, and cppcheck as before; keep the raw cppcheck output in a file ...

bash "${CI_GATE}" --wp vbat --root "${ROOT_DIR}" \
  --allowlist "${ROOT_DIR}/scripts/cppcheck_allowlist.txt" \
  --deviations "${ROOT_DIR}/docs/deviations.md" \
  --dev-prefix DEV-3 \
  --coverage-dir "${ROOT_DIR}/out_host/revd_0" \
  --coverage-dir "${ROOT_DIR}/out_host/revd_1" \
  --cppcheck-report "${CPPCHECK_RAW_0}" --cppcheck-report "${CPPCHECK_RAW_1}" \
  || exit 1
```

The gate must run before the script exits, while `out_host` still exists. The EXIT trap
then removes `out_host` on success and on failure.

`--coverage-dir` may be repeated (one per REV_D / build variant). Instead of, or in
addition to, coverage dirs, `--gcovr-json FILE` accepts `gcovr --json` output that was
produced with condition coverage.

DEV prefixes: safety_ctrl DEV-0, platform DEV-1, vbat DEV-3, can_inv DEV-4,
eth_net DEV-5, service DEV-6, supervision DEV-7.

## What it enforces

1. Strict FR-12 through `check_cppcheck_allowlist.py --strict-fr12 --deviations`: entries
   must be line- or symbol-keyed; stale or unused entries fail; the entry file and line
   must exist; every allowlist DEV id must appear in deviations.md. cppcheck
   `information` lines (nofile / checkersReport) are not findings and cannot be allowlisted.
2. Reverse DEV check: every DEV id with the WP prefix in deviations.md must be referenced
   by the allowlist, unless that row says "not a cppcheck", "not an allowlist" or
   "not a MISRA".
3. Coverage from `gcov -b -g` for each production `.gcda`: `Lines executed:100.00%`,
   `Taken at least once:100.00%` when branches exist, and
   `Condition outcomes covered:100.00%`. If the condition line is absent, the gate FAILS
   (the object was built without `-fcondition-coverage`). Unity, `test_*`, and objects from
   `tests/`, `stubs/`, `fakes/`, or sources outside `<root>/src` are excluded.
4. Naming sweep over the WP tree, excluding `out/` and `out_host/`.
5. The cleanup helper must have been installed for `<root>/out_host`; otherwise FAIL.

Exit status: 0 pass, 1 gate failure, 2 usage error.

## Self-test

```bash
bash ci/tests/test_wp_gate.sh
```

## Review checklist: every production loop (Lead ask-bvzqpk, extended by ask-p4trig)

Enforced structurally by the shared gate (`kdi1_bounded_loops.py`): `docs/bounded_loops.md` must exist, and every production loop must have a matching entry. Review still checks the mutant results in each row by hand.

Each WP ships `docs/bounded_loops.md` with one row per loop in production code, not only bounded wait and poll loops. Fixed-depth queue drains and array-iteration loops are included.

Each row records: loop `file:line`, bound macro or bound expression, the limit-1 success test and the never-arrives timeout test where the loop is a wait or poll, and the mutant results.

For every listed loop, the bound mutated by -1, by +1, and with `<` swapped for `<=` must be killed by a Unity test, or the surviving mutant must be recorded in `docs/bounded_loops.md` as provably equivalent, with the reason.

The file must exist, and every bound macro listed in it must appear in a test file under `tests/`.

## Gate fingerprint

`bash ci/scripts/kdi1_gate_fingerprint.sh` prints one sha256. It is the sha256 of the sorted `sha256sum` lines (hash, two spaces, path relative to `ci/`) of every file under `ci/scripts/` except `__pycache__`, every file under `ci/hook_defines/`, plus `ci/run_local.sh`, `ci/docker/Dockerfile` and `ci/.github/workflows/firmware-ci.yml`. The shared gate prints `gate fingerprint: <sha256>` in its header.

## Reverse DEV marker

Exact marker text, case-sensitive:

```
No tool finding expected: <reason>
```

It may be a whole line, or appear inside the DEV table row. It applies to the DEV ids on the same line. If that line has no DEV id, it applies to the DEV ids on the nearest preceding line that contains one. The reason is the text after the colon, up to the next `|` or the end of the line, trimmed. An empty reason fails.

A marked record passes even if the allowlist does not reference it. The gate prints `MARKED no tool finding expected: DEV-nnn: <reason> (Review sign-off)` for each marked record. A marked record that a finding does reference also passes. The earlier exemption phrases (`not a cppcheck`, `not an allowlist`, `not a MISRA`) still exempt an unreferenced record.

## Bounded-loop structural stage

`docs/bounded_loops.md` is required. Every `for`, `while` and `do` loop keyword in each CMake production TU, in the host config and each target config, at REV_D 0 and 1, must have a matching entry. The line is the line of the loop keyword.

Accepted entry tokens:

- backticked: `` `src/<file>.c:<line>` ``
- bare: `src/<file>.c:<line>`

Both forms are accepted anywhere in the file, including table rows. The path must be exactly `src/<file>.c`.

A missing file, a loop with no entry, or an entry whose line is not a loop keyword in any analysed config fails.

The `while` that closes a `do`/`while` is part of that `do` loop and does not need its own entry. Loops are found after preprocessing, so comments and string literals are ignored. A loop produced by macro expansion is attributed to the line gcc records for the expanded tokens, normally the invocation line in the TU. A loop keyword that exists only in a macro definition and is not expanded into the TU is not required. A loop attributed to a header rather than the production TU is ignored.

Mutation evidence (limit-1, never-arrives, +/-1 and `<=`) remains a Review checklist, not this structural stage.

## TARGET+USE_FREERTOS analysis config

If the WP CMakeLists.txt declares `option(... *_USE_FREERTOS ...)`, the analysis
matrix adds a target config that defines both the target macro and that option,
for REV_D 0 and 1. The option is a config dimension even when it defaults OFF.
cppcheck/MISRA and clang-tidy invocations in scripts/build_host.sh must include
`-D<OPTION>` together with the target macro, and the structural loop stage scans
that config.

FreeRTOS headers come from one read-only root, `KDI1_FREERTOS_INC`, the vendored
kernel directory containing `include/` and `portable/GCC/ARM_CM4_MPU`. If unset,
the gate resolves it from `platform/third_party/freertos`, then
`_wip/platform_*/third_party/freertos`. Required files: `include/FreeRTOS.h`,
`include/task.h`, `portable/GCC/ARM_CM4_MPU/portmacro.h`, and WP1
`include/FreeRTOSConfig.h` in the platform tree that owns the kernel. The version
must be `V11.3.3` as given by `tskKERNEL_VERSION_NUMBER` in `task.h`. A missing
or invalid root fails closed.

If `gcc -E` cannot include a header, the structural stage still scans the TU with
source conditionals so a loop under the target-only define is not dropped.
