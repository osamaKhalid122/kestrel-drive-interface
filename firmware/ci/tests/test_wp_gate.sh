#!/usr/bin/env bash
# Negative self-tests for scripts/kdi1_wp_gate.sh. Fixture WP under ci/out/selftest/gate.
set -uo pipefail
CI_DIR="$(cd -P -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd -P)" || exit 1
GATE="${CI_DIR}/scripts/kdi1_wp_gate.sh"
T="${CI_DIR}/out/selftest/gate"
rm -rf "${T}"
pass=0; fail=0

mkfixture() { # mkfixture <dir> <cond: yes|no>
  local d="$1" cond="$2"
  mkdir -p "${d}/src" "${d}/src/stubs" "${d}/include" "${d}/tests" "${d}/scripts" "${d}/docs" "${d}/out_host/cov"
  cat > "${d}/include/fixture_hooks.h" <<'C'
#ifndef FIXTURE_HOOKS_H
#define FIXTURE_HOOKS_H
#if defined(FIXTURE_TEST_HOOKS) && defined(BUILD_PROFILE_RELEASE)
#error "FIXTURE_TEST_HOOKS must not be defined in RELEASE builds"
#endif
#if defined(FIXTURE_HOOK_B) && defined(BUILD_PROFILE_RELEASE)
#error "FIXTURE_HOOK_B must not be defined in RELEASE builds"
#endif
#endif
C
  cat > "${d}/src/mod.c" <<'C'
#include <stdint.h>
#include "fixture_hooks.h"
int32_t mod_classify(int32_t v, int32_t lo, int32_t hi)
{
    int32_t r = 0;
    if ((v >= lo) && (v <= hi)) { r = 1; } else { r = -1; }
    return r;
}
C
  local cf=()
  [[ "${cond}" == "yes" ]] && cf=(-fcondition-coverage)
  gcc -std=c11 -O0 -I"${d}/include" --coverage "${cf[@]}" -c "${d}/src/mod.c" -o "${d}/out_host/cov/mod.o"
  cat > "${d}/tests_main.c" <<'C'
#include <stdint.h>
#include "fixture_hooks.h"
int32_t mod_classify(int32_t v, int32_t lo, int32_t hi);
int main(void)
{
    (void)mod_classify(5, 0, 10);
    (void)mod_classify(-1, 0, 10);
    (void)mod_classify(11, 0, 10);
    (void)mod_classify(0, 0, 10);
    (void)mod_classify(10, 0, 10);
    return 0;
}
C
  gcc -std=c11 -O0 -I"${d}/include" "${d}/tests_main.c" "${d}/out_host/cov/mod.o" -o "${d}/out_host/cov/t" --coverage
  "${d}/out_host/cov/t"
  cp "${d}/tests_main.c" "${d}/tests/test_fixture.c"
  sed -i '1i #include "fixture_hooks.h"' "${d}/tests/test_fixture.c"
  cat > "${d}/src/stubs/fixture_stub.c" <<'C'
#include <stdint.h>
#include "fixture_hooks.h"
int32_t fixture_stub_value(void)
{
    return 0;
}
C
  : > "${d}/scripts/cppcheck_allowlist.txt"
  cat > "${d}/CMakeLists.txt" <<'C'
add_library(fixture STATIC src/mod.c)
C
  cat > "${d}/scripts/build_host.sh" <<'C'
#!/usr/bin/env bash
# Fixture analysis invocations. The shared gate reads these; it does not run this script.
SRCS=(
  "${ROOT_DIR}/src/mod.c"
)
for rev_d in 0 1; do
  clang-tidy "${SRCS[@]}" -- -std=c11 -DKDI1_BOARD_REV_D="${rev_d}"
  cppcheck --enable=all "${SRCS[@]}" -DKDI1_BOARD_REV_D="${rev_d}"
done
C
  printf '| note | fixture has no deviations |\n' > "${d}/docs/deviations.md"
  printf "# bounded loops\n" > "${d}/docs/bounded_loops.md"
  cppcheck --enable=all --std=c11 --suppress=unusedFunction -q "${d}/src/mod.c" > "${d}/cppcheck.txt" 2>&1
}

run_gate() { # run_gate <dir> [cleanup yes|no]
  local d="$1" cl="${2:-yes}" rc=0
  if [[ "${cl}" == "yes" ]]; then
    bash -c 'source "$1"; kdi1_gate_install_cleanup "$2/out_host"; kdi1_wp_gate_main --wp fixture --root "$2" --allowlist "$2/scripts/cppcheck_allowlist.txt" --deviations "$2/docs/deviations.md" --dev-prefix DEV-9 --coverage-dir "$2/out_host/cov" --cppcheck-report "$2/cppcheck.txt"; rc=$?; exit $rc' _ "${GATE}" "${d}" > "${d}/gate.log" 2>&1 || rc=$?
  else
    bash "${GATE}" --wp fixture --root "${d}" --allowlist "${d}/scripts/cppcheck_allowlist.txt" --deviations "${d}/docs/deviations.md" --dev-prefix DEV-9 --coverage-dir "${d}/out_host/cov" --cppcheck-report "${d}/cppcheck.txt" > "${d}/gate.log" 2>&1 || rc=$?
  fi
  printf '%s' "${rc}"
}
check() { # check <label> <want: pass|fail> <rc> <dir> [pattern]
  local label="$1" want="$2" rc="$3" d="$4" pat="${5:-}"
  local ok=1
  if [[ "${want}" == "pass" && "${rc}" -eq 0 ]]; then ok=0; fi
  if [[ "${want}" == "fail" && "${rc}" -ne 0 ]]; then ok=0; fi
  if [[ -n "${pat}" ]] && ! grep -q -- "${pat}" "${d}/gate.log"; then ok=1; fi
  if [[ "${ok}" -eq 0 ]]; then pass=$((pass + 1)); echo "PASS ${label} (exit ${rc})"
  else fail=$((fail + 1)); echo "FAIL ${label} (exit ${rc})"; sed 's/^/    /' "${d}/gate.log"; fi
}

# baseline
D="${T}/base"; mkfixture "${D}" yes
rc=$(run_gate "${D}"); check "baseline fixture passes" pass "${rc}" "${D}" "kdi1_wp_gate fixture: PASS"
if [[ ! -d "${D}/out_host" ]]; then pass=$((pass + 1)); echo "PASS baseline: EXIT trap removed out_host"
else fail=$((fail + 1)); echo "FAIL baseline: out_host left behind"; fi

# stale allowlist entry
D="${T}/stale"; mkfixture "${D}" yes
echo '| DEV-901 | fixture |' >> "${D}/docs/deviations.md"
echo 'DEV-901 | src/mod.c | misra-c2012-1.1 | 1' >> "${D}/scripts/cppcheck_allowlist.txt"
rc=$(run_gate "${D}"); check "stale allowlist entry fails" fail "${rc}" "${D}" "stale allowlist entry"

# missing DEV row: allowlist DEV id absent from deviations.md
D="${T}/devrow"; mkfixture "${D}" yes
cppcheck --enable=all --std=c11 -q "${D}/src/mod.c" 2>&1 | head -0
rc=$(run_gate "${D}")
# reverse: deviations row not referenced by allowlist
D="${T}/devrev"; mkfixture "${D}" yes
echo '| DEV-902 | fixture row with no allowlist entry |' >> "${D}/docs/deviations.md"
rc=$(run_gate "${D}"); check "DEV row missing from allowlist (reverse) fails" fail "${rc}" "${D}" "not referenced by the allowlist: DEV-902"

# allowlist entry whose DEV id is not in deviations.md
D="${T}/devmissing"; mkfixture "${D}" yes
line=$(grep -n 'mod_classify' "${D}/src/mod.c" | head -n1 | cut -d: -f1)
echo "DEV-999 | src/mod.c | unusedFunction | ${line}" >> "${D}/scripts/cppcheck_allowlist.txt"
rc=$(run_gate "${D}"); check "allowlist DEV id missing from deviations.md fails" fail "${rc}" "${D}" "DEV-999 is not recorded"

# no -fcondition-coverage
D="${T}/nocond"; mkfixture "${D}" no
rc=$(run_gate "${D}"); check "build without -fcondition-coverage fails" fail "${rc}" "${D}" "built without -fcondition-coverage"

# out_host left behind: cleanup helper not installed
D="${T}/noclean"; mkfixture "${D}" yes
rc=$(run_gate "${D}" no); check "cleanup trap not installed fails" fail "${rc}" "${D}" "FAIL cleanup"
if [[ -d "${D}/out_host" ]]; then echo "  (out_host still present after run without the helper, as expected)"; fi

# cleanup on failure path: gate fails, trap still removes out_host
D="${T}/failclean"; mkfixture "${D}" no
rc=$(run_gate "${D}")
if [[ ! -d "${D}/out_host" ]]; then pass=$((pass + 1)); echo "PASS failing gate still removes out_host via EXIT trap"
else fail=$((fail + 1)); echo "FAIL out_host left behind after failing gate"; fi

# DEV id whole-token matching: suffix rename and prefix collision, both directions
D="${T}/devsuffix"; mkfixture "${D}" yes
printf '| DEV-503x | renamed row |\n' > "${D}/docs/deviations.md"
echo 'DEV-503 | src/mod.c | unusedFunction | 2' >> "${D}/scripts/cppcheck_allowlist.txt"
rc=$(run_gate "${D}"); check "suffix rename DEV-503x in deviations.md does not satisfy DEV-503" fail "${rc}" "${D}" "DEV-503 is not recorded"

D="${T}/devprefix"; mkfixture "${D}" yes
printf '| DEV-503 | row |\n' > "${D}/docs/deviations.md"
echo 'DEV-50 | src/mod.c | unusedFunction | 2' >> "${D}/scripts/cppcheck_allowlist.txt"
rc=$(run_gate "${D}"); check "prefix collision: DEV-503 in deviations.md does not satisfy DEV-50" fail "${rc}" "${D}" "DEV-50 is not recorded"

D="${T}/devsuffix_rev"; mkfixture "${D}" yes
printf '| DEV-903 | row |\n| DEV-902x | renamed row |\n' > "${D}/docs/deviations.md"
echo 'DEV-903 | src/mod.c | unusedFunction | 2' >> "${D}/scripts/cppcheck_allowlist.txt"
echo 'DEV-902 | src/mod.c | unusedFunction | 2' >> "${D}/scripts/cppcheck_allowlist.txt"
rc=$(run_gate "${D}"); check "reverse: allowlist DEV-902 not satisfied by deviations DEV-902x" fail "${rc}" "${D}" ""

D="${T}/devprefix_rev"; mkfixture "${D}" yes
printf '| DEV-90 | row |\n' > "${D}/docs/deviations.md"
echo 'DEV-903 | src/mod.c | unusedFunction | 2' >> "${D}/scripts/cppcheck_allowlist.txt"
rc=$(run_gate "${D}"); check "reverse: prefix collision DEV-90 vs allowlist DEV-903 fails" fail "${rc}" "${D}" "not referenced by the allowlist: DEV-90"

D="${T}/devexact"; mkfixture "${D}" yes
sed -i 's/    int32_t r = 0;/    int32_t r = 0;\n    int32_t unused_fixture = 3;/' "${D}/src/mod.c"
cppcheck --enable=all --std=c11 --suppress=unusedFunction -q "${D}/src/mod.c" > "${D}/cppcheck.txt" 2>&1
uline=$(grep -n unused_fixture "${D}/src/mod.c" | head -n1 | cut -d: -f1)
printf '| DEV-901 | row |\n' > "${D}/docs/deviations.md"
echo "DEV-901 | src/mod.c | unreadVariable | ${uline}" >> "${D}/scripts/cppcheck_allowlist.txt"
rc=$(run_gate "${D}"); check "exact DEV id in both directions passes" pass "${rc}" "${D}" "PASS DEV cross-check"

# 0-branch TU built WITH -fcondition-coverage: gcov prints no condition line, must pass
D="${T}/nobranch_flag"; mkfixture "${D}" yes
printf '#include <stdint.h>\nint32_t nb_add(int32_t a, int32_t b) { return a + b; }\n' > "${D}/src/nb.c"
gcc -std=c11 -O0 --coverage -fcondition-coverage -c "${D}/src/nb.c" -o "${D}/out_host/cov/nb.o"
sed -i '/^#include <stdint.h>/a extern int32_t nb_add(int32_t, int32_t);' "${D}/tests_main.c"
sed -i 's/    return 0;/    (void)nb_add(1, 2);\n    return 0;/' "${D}/tests_main.c"
gcc -std=c11 -O0 -I"${D}/include" "${D}/tests_main.c" "${D}/out_host/cov/mod.o" "${D}/out_host/cov/nb.o" -o "${D}/out_host/cov/t" --coverage
"${D}/out_host/cov/t"
cp "${D}/tests_main.c" "${D}/tests/test_fixture.c"
rc=$(run_gate "${D}"); check "0/0 TU built with -fcondition-coverage is skipped, skip line logged" pass "${rc}" "${D}" "^SKIP condition assert: fixture/nb (0 branches, 0 conditions)$"

# 0-branch TU built WITHOUT -fcondition-coverage must fail (flag read from .gcno)
D="${T}/nobranch_noflag"; mkfixture "${D}" yes
printf '#include <stdint.h>\nint32_t nb_add(int32_t a, int32_t b) { return a + b; }\n' > "${D}/src/nb.c"
gcc -std=c11 -O0 --coverage -c "${D}/src/nb.c" -o "${D}/out_host/cov/nb.o"
sed -i '/^#include <stdint.h>/a extern int32_t nb_add(int32_t, int32_t);' "${D}/tests_main.c"
sed -i 's/    return 0;/    (void)nb_add(1, 2);\n    return 0;/' "${D}/tests_main.c"
gcc -std=c11 -O0 -I"${D}/include" "${D}/tests_main.c" "${D}/out_host/cov/mod.o" "${D}/out_host/cov/nb.o" -o "${D}/out_host/cov/t" --coverage
"${D}/out_host/cov/t"
cp "${D}/tests_main.c" "${D}/tests/test_fixture.c"
rc=$(run_gate "${D}"); check "0-branch TU built without -fcondition-coverage fails" fail "${rc}" "${D}" "built without -fcondition-coverage"

# branched TU without the flag still fails
D="${T}/nocond"; mkfixture "${D}" no
rc=$(run_gate "${D}"); check "branched TU built without -fcondition-coverage fails" fail "${rc}" "${D}" "built without -fcondition-coverage"

# sanitizer stage: clean fixture passes
D="${T}/san_clean"; mkfixture "${D}" yes
rc=$(run_gate "${D}"); check "sanitizer: clean fixture passes" pass "${rc}" "${D}" "PASS sanitizer stage"

# sanitizer stage: seeded global buffer overflow fails
D="${T}/san_overflow"; mkfixture "${D}" yes
cat >> "${D}/src/mod.c" <<'C'
int32_t mod_overflow(void)
{
    int32_t buf[4] = {0, 0, 0, 0};
    int32_t idx = 4;
    buf[idx] = 1;
    return buf[0];
}
C
sed -i 's/    return 0;/    (void)mod_overflow();/' "${D}/tests/test_fixture.c"
sed -i '/^#include <stdint.h>/a extern int32_t mod_overflow(void);' "${D}/tests/test_fixture.c"
rc=$(run_gate "${D}"); check "sanitizer: seeded overflow fails" fail "${rc}" "${D}" "index 4 out of bounds"

# sanitizer stage: seeded UB (signed overflow) fails
D="${T}/san_ub"; mkfixture "${D}" yes
cat >> "${D}/src/mod.c" <<'C'
int32_t mod_ub(int32_t v)
{
    return v + 1;
}
C
sed -i 's/    return 0;/    (void)mod_ub(2147483647);/' "${D}/tests/test_fixture.c"
sed -i '/^#include <stdint.h>/a extern int32_t mod_ub(int32_t);' "${D}/tests/test_fixture.c"
rc=$(run_gate "${D}"); check "sanitizer: seeded UB fails" fail "${rc}" "${D}" "runtime error"

# release-hook stage: missing RELEASE guard fails
D="${T}/hook_noguard"; mkfixture "${D}" yes
sed -i '/^#if defined(FIXTURE_TEST_HOOKS)/,/^#endif/d' "${D}/include/fixture_hooks.h"
rc=$(run_gate "${D}"); check "release-hook: missing #error guard fails" fail "${rc}" "${D}" "missing RELEASE #error guard"

# release-hook stage: hook symbol present in M7 RELEASE object fails
D="${T}/hook_symbol"; mkfixture "${D}" yes
printf '\nint32_t mod_test_peek(void) { return 1; }\n' >> "${D}/src/mod.c"
rc=$(run_gate "${D}"); check "release-hook: *_test_* symbol in M7 RELEASE fails" fail "${rc}" "${D}" "hook symbol(s) present in M7 RELEASE objects: mod_test_peek"


# release-hook stage: stub TU guarded only by an included header; header guard stripped
D="${T}/hook_stub_header"; mkfixture "${D}" yes
sed -i '/^#if defined(FIXTURE_TEST_HOOKS)/,/^#endif/d' "${D}/include/fixture_hooks.h"
# production TU keeps its own guard, so only the host-only TUs lose protection
cat >> "${D}/src/mod.c" <<'C'
#if defined(FIXTURE_TEST_HOOKS) && defined(BUILD_PROFILE_RELEASE)
#error "FIXTURE_TEST_HOOKS must not be defined in RELEASE builds"
#endif
C
rc=$(run_gate "${D}"); check "release-hook: stub guarded only by stripped header fails" fail "${rc}" "${D}" "src/stubs/fixture_stub.c compiled with -DBUILD_PROFILE_RELEASE -DFIXTURE_TEST_HOOKS"


# sanitizer stage: hook-dependent tests pass only when the WP declared defines are applied
D="${T}/san_hookdep"; mkfixture "${D}" yes
cat >> "${D}/src/mod.c" <<'C'
#if defined(FIXTURE_TEST_HOOKS)
int32_t mod_hook_value(void) { return 7; }
#endif
C
sed -i '/^#include <stdint.h>/a extern int32_t mod_hook_value(void);' "${D}/tests/test_fixture.c"
sed -i 's/    return 0;/    (void)mod_hook_value();\n    return 0;/' "${D}/tests/test_fixture.c"
rc=$(run_gate "${D}"); check "sanitizer: hook-dependent test passes with declared defines" pass "${rc}" "${D}" "sanitizer hook defines: FIXTURE_TEST_HOOKS"
rc=0
bash -c 'source "$1"; kdi1_gate_install_cleanup "$2/out_host"; kdi1_wp_gate_main --wp fixture_nodef --root "$2" --allowlist "$2/scripts/cppcheck_allowlist.txt" --deviations "$2/docs/deviations.md" --dev-prefix DEV-9 --coverage-dir "$2/out_host/cov" --cppcheck-report "$2/cppcheck.txt"' _ "${GATE}" "${D}" > "${D}/gate_nodef.log" 2>&1 || rc=$?
cp "${D}/gate_nodef.log" "${D}/gate.log"
check "sanitizer: hook-dependent test fails when declared defines are not applied" fail "${rc}" "${D}" "undefined reference to"


# sanitizer stage: every declared hook define is applied, not only the first
D="${T}/san_all_hooks"; mkfixture "${D}" yes
cat >> "${D}/src/mod.c" <<'C'
#if defined(FIXTURE_HOOK_B)
int32_t mod_hook_b_value(void) { return 3; }
#endif
C
sed -i '/^#include <stdint.h>/a extern int32_t mod_hook_b_value(void);' "${D}/tests/test_fixture.c"
sed -i 's/    return 0;/    (void)mod_hook_b_value();\n    return 0;/' "${D}/tests/test_fixture.c"
rc=$(run_gate "${D}"); check "sanitizer: second declared hook define is applied" pass "${rc}" "${D}" "sanitizer hook defines: FIXTURE_TEST_HOOKS FIXTURE_HOOK_B"

# release-hook stage: vendored third_party sources are skipped and the skip is logged
D="${T}/hook_third_party"; mkfixture "${D}" yes
mkdir -p "${D}/third_party/vendor"
printf 'int vendor_tu(void) { return 0; }\n' > "${D}/third_party/vendor/port.c"
rc=$(run_gate "${D}"); check "release-hook: third_party source is skipped" pass "${rc}" "${D}" "SKIP release-hook vendored: third_party/vendor/port.c"

# sibling includes resolved from KDI1_ROOT when the WP sits under _wip/
D="${T}/nested_root/_wip/fixture"; mkfixture "${D}" yes
mkdir -p "${T}/nested_root/safety_ctrl/include"
printf '#ifndef SIB_H\n#define SIB_H\n#endif\n' > "${T}/nested_root/safety_ctrl/include/sib.h"
sed -i '1a #include "sib.h"' "${D}/src/mod.c"
rc=0
KDI1_ROOT="${T}/nested_root" bash -c 'source "$1"; kdi1_gate_install_cleanup "$2/out_host"; kdi1_wp_gate_main --wp fixture --root "$2" --allowlist "$2/scripts/cppcheck_allowlist.txt" --deviations "$2/docs/deviations.md" --dev-prefix DEV-9 --coverage-dir "$2/out_host/cov" --cppcheck-report "$2/cppcheck.txt"' _ "${GATE}" "${D}" > "${D}/gate.log" 2>&1 || rc=$?
check "sibling include resolved from KDI1_ROOT for nested WP" pass "${rc}" "${D}" "PASS release-hook stage"

# default sibling resolution (no KDI1_ROOT): scripts live in <kdi1>/ci/scripts,
# so the kdi1 root is three levels above the sanitizer script, not two.
NR="${T}/default_root"
mkdir -p "${NR}/ci"
cp -a "${CI_DIR}/scripts" "${NR}/ci/scripts"
cp -a "${CI_DIR}/hook_defines" "${NR}/ci/hook_defines"
D="${NR}/_wip/fixture"; mkfixture "${D}" yes
mkdir -p "${NR}/safety_ctrl/include"
printf '#ifndef SIB_H\n#define SIB_H\n#endif\n' > "${NR}/safety_ctrl/include/sib.h"
sed -i '1a #include "sib.h"' "${D}/src/mod.c"
rc=0
env -u KDI1_ROOT bash -c 'source "$1"; kdi1_gate_install_cleanup "$2/out_host"; kdi1_wp_gate_main --wp fixture --root "$2" --allowlist "$2/scripts/cppcheck_allowlist.txt" --deviations "$2/docs/deviations.md" --dev-prefix DEV-9 --coverage-dir "$2/out_host/cov" --cppcheck-report "$2/cppcheck.txt"' _ "${NR}/ci/scripts/kdi1_wp_gate.sh" "${D}" > "${D}/gate.log" 2>&1 || rc=$?
check "sibling include resolved from ci/../.. without KDI1_ROOT" pass "${rc}" "${D}" "PASS sanitizer stage"

# analysis-set stage: production .c in CMake but dropped from analysis fails
D="${T}/analysis_drop"; mkfixture "${D}" yes
printf 'add_library(fixture STATIC src/mod.c src/extra.c)\n' > "${D}/CMakeLists.txt"
printf '#include <stdint.h>\nint32_t extra_fn(void) { return 1; }\n' > "${D}/src/extra.c"
rc=$(run_gate "${D}"); check "analysis set: CMake production .c dropped from analysis fails" fail "${rc}" "${D}" "production .c missing from cppcheck/MISRA set: src/extra.c"

# analysis matrix (ask-efbljo): a production TU built in the target config but analysed only on the host fails
D="${T}/analysis_target_gap"; mkfixture "${D}" yes
cat > "${D}/CMakeLists.txt" <<'C'
set(KDI1_BOARD_REV_D 0 CACHE STRING "rev")
add_library(fixture STATIC src/mod.c)
if(CMAKE_CROSSCOMPILING)
  target_sources(fixture PRIVATE src/hw_target.c)
  target_compile_definitions(fixture PRIVATE FIXTURE_TARGET_STM32H7=1)
endif()
C
printf '#include <stdint.h>\nint32_t hw_target_fn(void) { return 1; }\n' > "${D}/src/hw_target.c"
cat > "${D}/scripts/build_host.sh" <<'C'
#!/usr/bin/env bash
SRCS=(
  "${ROOT_DIR}/src/mod.c"
  "${ROOT_DIR}/src/hw_target.c"
)
for rev_d in 0 1; do
  clang-tidy "${SRCS[@]}" -- -std=c11 -DKDI1_BOARD_REV_D="${rev_d}"
  cppcheck --enable=all "${SRCS[@]}" -DKDI1_BOARD_REV_D="${rev_d}"
  arm-none-eabi-gcc -DFIXTURE_TARGET_STM32H7 -DKDI1_BOARD_REV_D="${rev_d}" -c "${ROOT_DIR}/src/hw_target.c"
done
C
rc=$(run_gate "${D}"); check "analysis matrix: target-config TU not analysed there fails" fail "${rc}" "${D}" "not analysed by cppcheck/MISRA in every build config: src/hw_target.c \\[target FIXTURE_TARGET_STM32H7"

# same fixture, with the target define on both analysers for REV_D 0 and 1, passes the matrix
D="${T}/analysis_target_ok"; mkfixture "${D}" yes
cat > "${D}/CMakeLists.txt" <<'C'
set(KDI1_BOARD_REV_D 0 CACHE STRING "rev")
add_library(fixture STATIC src/mod.c)
if(CMAKE_CROSSCOMPILING)
  target_sources(fixture PRIVATE src/hw_target.c)
  target_compile_definitions(fixture PRIVATE FIXTURE_TARGET_STM32H7=1)
endif()
C
printf '#include <stdint.h>\nint32_t hw_target_fn(void) { return 1; }\n' > "${D}/src/hw_target.c"
cat > "${D}/scripts/build_host.sh" <<'C'
#!/usr/bin/env bash
SRCS=(
  "${ROOT_DIR}/src/mod.c"
)
HW=(
  "${ROOT_DIR}/src/hw_target.c"
)
for rev_d in 0 1; do
  clang-tidy "${SRCS[@]}" -- -std=c11 -DKDI1_BOARD_REV_D="${rev_d}"
  cppcheck --enable=all "${SRCS[@]}" -DKDI1_BOARD_REV_D="${rev_d}"
  clang-tidy "${SRCS[@]}" "${HW[@]}" -- -std=c11 -DFIXTURE_TARGET_STM32H7 -DKDI1_BOARD_REV_D="${rev_d}"
  cppcheck --enable=all "${SRCS[@]}" "${HW[@]}" -DFIXTURE_TARGET_STM32H7 -DKDI1_BOARD_REV_D="${rev_d}"
done
C
rc=$(run_gate "${D}"); check "analysis matrix: target config analysed for REV_D 0 and 1 passes" pass "${rc}" "${D}" "PASS analysis matrix: every CMake production TU is in the cppcheck/MISRA set"


# reverse DEV marker
D="${T}/dev_mark_reason"; mkfixture "${D}" yes
echo '| DEV-902 | conservative | No tool finding expected: rule is documentary only |' >> "${D}/docs/deviations.md"
rc=$(run_gate "${D}"); check "reverse DEV: marked with a reason passes and is listed" pass "${rc}" "${D}" "MARKED no tool finding expected: DEV-902: rule is documentary only"

D="${T}/dev_mark_empty"; mkfixture "${D}" yes
echo '| DEV-902 | conservative | No tool finding expected: |' >> "${D}/docs/deviations.md"
rc=$(run_gate "${D}"); check "reverse DEV: marked without a reason fails" fail "${rc}" "${D}" "empty reason"

D="${T}/dev_unmarked"; mkfixture "${D}" yes
echo '| DEV-902 | fixture row with no allowlist entry |' >> "${D}/docs/deviations.md"
rc=$(run_gate "${D}"); check "reverse DEV: unmarked and unreferenced fails" fail "${rc}" "${D}" "not referenced by the allowlist: DEV-902"

# FR-12 strict for every WP: undocumented finding fails the gate
D="${T}/fr12_undoc"; mkfixture "${D}" yes
printf 'src/mod.c:6:1: style: unused function [unusedFunction]\n' > "${D}/cppcheck.txt"
rc=$(run_gate "${D}"); check "FR-12: undocumented finding fails the gate" fail "${rc}" "${D}" "undocumented"

# bounded loops structural stage
D="${T}/bl_missing_doc"; mkfixture "${D}" yes
rm -f "${D}/docs/bounded_loops.md"
rc=$(run_gate "${D}"); check "bounded loops: missing doc fails" fail "${rc}" "${D}" "docs/bounded_loops.md missing"

D="${T}/bl_missing_entry"; mkfixture "${D}" yes
cat > "${D}/src/mod.c" <<'C'
#include <stdint.h>
#include "fixture_hooks.h"
int32_t mod_classify(int32_t v, int32_t lo, int32_t hi)
{
    int32_t r = 0;
    for (int32_t i = 0; i < 2; i++) { r += i; }
    if ((v >= lo) && (v <= hi)) { r = 1; } else { r = -1; }
    return r;
}
C
gcc -std=c11 -O0 -I"${D}/include" --coverage -fcondition-coverage -c "${D}/src/mod.c" -o "${D}/out_host/cov/mod.o"
gcc -std=c11 -O0 -I"${D}/include" "${D}/tests_main.c" "${D}/out_host/cov/mod.o" -o "${D}/out_host/cov/t" --coverage
"${D}/out_host/cov/t" >/dev/null
rc=$(run_gate "${D}"); check "bounded loops: missing entry fails" fail "${rc}" "${D}" "missing entry src/mod.c:6"

D="${T}/bl_stale"; mkfixture "${D}" yes
printf '| `src/mod.c:99` | stale |\n' > "${D}/docs/bounded_loops.md"
rc=$(run_gate "${D}"); check "bounded loops: stale line fails" fail "${rc}" "${D}" "stale entry src/mod.c:99"

D="${T}/bl_ok"; mkfixture "${D}" yes
cat > "${D}/src/mod.c" <<'C'
#include <stdint.h>
#include "fixture_hooks.h"
int32_t mod_classify(int32_t v, int32_t lo, int32_t hi)
{
    int32_t r = 0;
    for (int32_t i = 0; i < 2; i++) { r += i; }
    if ((v >= lo) && (v <= hi)) { r = 1; } else { r = -1; }
    return r;
}
C
gcc -std=c11 -O0 -I"${D}/include" --coverage -fcondition-coverage -c "${D}/src/mod.c" -o "${D}/out_host/cov/mod.o"
gcc -std=c11 -O0 -I"${D}/include" "${D}/tests_main.c" "${D}/out_host/cov/mod.o" -o "${D}/out_host/cov/t" --coverage
"${D}/out_host/cov/t" >/dev/null
printf '| src/mod.c:6 loop |\n' > "${D}/docs/bounded_loops.md"
rc=$(run_gate "${D}"); check "bounded loops: matching bare src/file.c:line passes" pass "${rc}" "${D}" "PASS bounded-loop stage"

# coverage union: tests/ file below 100% must not fail; src/ file below 100% must fail
CU="${CI_DIR}/scripts/coverage_union.py"
mkcov() { # mkcov <dir> <src-rel> <partial>
  local d="$1" rel="$2"
  mkdir -p "${d}/build" "$(dirname "${d}/${rel}")"
  cat > "${d}/${rel}" <<'C'
#include <stdint.h>
int32_t cov_fn(int32_t v)
{
    if (v > 0) { return 1; }
    return 0;
}
C
  gcc -std=c11 -O0 --coverage -fcondition-coverage -c "${d}/${rel}" -o "${d}/build/obj.o"
  printf 'int cov_fn(int); int main(void) { return cov_fn(1); }\n' > "${d}/build/main.c"
  gcc -std=c11 --coverage "${d}/build/main.c" "${d}/build/obj.o" -o "${d}/build/run"
  "${d}/build/run"
  printf '%s' "${d}/build/obj" > "${d}/0.src"
  cp "${d}/build/obj.gcda" "${d}/0_obj.gcda"
  cp "${d}/build/obj.gcno" "${d}/0_obj.gcno"
}
CD="${T}/cov_tests"; mkcov "${CD}" "tests/fake_adc_hw.c"; mv "${CD}/0_obj.gcda" "${CD}/0_fake_adc_hw.gcda"; mv "${CD}/0_obj.gcno" "${CD}/0_fake_adc_hw.gcno"
crc=0; python3 "${CU}" "${CD}" > "${CD}/cu.log" 2>&1 || crc=$?
if [[ "${crc}" -eq 0 ]] && ! grep -q 'fake_adc_hw' "${CD}/cu.log"; then pass=$((pass+1)); echo "PASS coverage union: tests/ file below 100% does not fail (exit ${crc})"
else fail=$((fail+1)); echo "FAIL coverage union: tests/ file below 100% does not fail (exit ${crc})"; cat "${CD}/cu.log"; fi
CD="${T}/cov_src"; mkcov "${CD}" "src/prod.c"
crc=0; python3 "${CU}" "${CD}" > "${CD}/cu.log" 2>&1 || crc=$?
if [[ "${crc}" -ne 0 ]]; then pass=$((pass+1)); echo "PASS coverage union: src/ file below 100% fails (exit ${crc})"
else fail=$((fail+1)); echo "FAIL coverage union: src/ file below 100% fails (exit ${crc})"; cat "${CD}/cu.log"; fi


# TARGET+USE_FREERTOS: a task TU analysed only with the option OFF must fail,
# and a loop inside that block must be seen by the structural stage.
mkfr() {
  local d="$1"
  mkfixture "${d}" yes
  cat >> "${d}/CMakeLists.txt" <<'C'
option(FIXTURE_USE_FREERTOS "Build with FreeRTOS task" OFF)
C
  cat > "${d}/src/fixture_task.c" <<'C'
#include <stdint.h>
#ifdef FIXTURE_USE_FREERTOS
void fixture_task(void)
{
    for (;;) {
    }
}
#endif
C
  sed -i 's/add_library(fixture STATIC src\/mod.c)/add_library(fixture STATIC src\/mod.c src\/fixture_task.c)/' "${d}/CMakeLists.txt"
  cat > "${d}/scripts/build_host.sh" <<'C'
#!/usr/bin/env bash
SRCS=(
  "${ROOT_DIR}/src/mod.c"
  "${ROOT_DIR}/src/fixture_task.c"
)
for rev_d in 0 1; do
  clang-tidy "${SRCS[@]}" -- -std=c11 -DKDI1_BOARD_REV_D="${rev_d}"
  cppcheck --enable=all "${SRCS[@]}" -DKDI1_BOARD_REV_D="${rev_d}"
  clang-tidy "${SRCS[@]}" -- -std=c11 -DFIXTURE_TARGET_STM32H7 -DKDI1_BOARD_REV_D="${rev_d}"
  cppcheck --enable=all "${SRCS[@]}" -DFIXTURE_TARGET_STM32H7 -DKDI1_BOARD_REV_D="${rev_d}"
done
C
}
D="${T}/fr_off"; mkfr "${D}"
rc=$(run_gate "${D}"); check "USE_FREERTOS: task TU analysed only with option OFF fails" fail "${rc}" "${D}" "FIXTURE_USE_FREERTOS"

D="${T}/fr_loop"; mkfr "${D}"
printf '# bounded loops\n' > "${D}/docs/bounded_loops.md"
rc=$(run_gate "${D}"); check "USE_FREERTOS: missing loop entry inside target-only block fails" fail "${rc}" "${D}" "missing entry src/fixture_task.c:5"

D="${T}/fr_inc_bad"; mkfr "${D}"
rc=0
bash -c 'source "$1"; kdi1_gate_install_cleanup "$2/out_host"; export KDI1_FREERTOS_INC=/tmp/kdi1_no_such_freertos; kdi1_wp_gate_main --wp fixture --root "$2" --allowlist "$2/scripts/cppcheck_allowlist.txt" --deviations "$2/docs/deviations.md" --dev-prefix DEV-9 --coverage-dir "$2/out_host/cov" --cppcheck-report "$2/cppcheck.txt"' _ "${GATE}" "${D}" > "${D}/gate.log" 2>&1 || rc=$?
check "USE_FREERTOS: invalid KDI1_FREERTOS_INC fails" fail "${rc}" "${D}" "KDI1_FREERTOS_INC"

D="${T}/fr_inc_missing"; mkfr "${D}"
rc=$(run_gate "${D}"); check "USE_FREERTOS: missing kernel headers fail closed" fail "${rc}" "${D}" "KDI1_FREERTOS_INC"

# WP8-F1: fingerprint covers every file under hook_defines/.
FP="${CI_DIR}/scripts/kdi1_gate_fingerprint.sh"
FPD="${T}/fp_probe"
rm -rf "${FPD}"
mkdir -p "${FPD}"
tar -C "${CI_DIR}" --exclude='./out' --exclude='__pycache__' -cf - . | tar -C "${FPD}" -xf -
fp0="$(bash "${FP}")"
fp_copy="$(bash "${FPD}/scripts/kdi1_gate_fingerprint.sh")"
if [[ -n "${fp0}" && "${fp0}" == "${fp_copy}" ]]; then
  pass=$((pass+1)); echo "PASS fingerprint: identical copy has the same fingerprint"
else
  fail=$((fail+1)); echo "FAIL fingerprint: copy fingerprint differs (${fp0} vs ${fp_copy})"
fi
printf 'EXTRA_HOOK\n' >> "${FPD}/hook_defines/safety_ctrl.txt"
fp1="$(bash "${FPD}/scripts/kdi1_gate_fingerprint.sh")"
if [[ -n "${fp1}" && "${fp1}" != "${fp0}" ]]; then
  pass=$((pass+1)); echo "PASS fingerprint: appending a line to hook_defines/safety_ctrl.txt changes the fingerprint"
else
  fail=$((fail+1)); echo "FAIL fingerprint: hook_defines/safety_ctrl.txt edit left fingerprint unchanged (${fp1})"
fi
rm -rf "${FPD}/hook_defines"
frc=0
bash "${FPD}/scripts/kdi1_gate_fingerprint.sh" > "${FPD}/fp_missing.log" 2>&1 || frc=$?
if [[ "${frc}" -ne 0 ]]; then
  pass=$((pass+1)); echo "PASS fingerprint: missing hook_defines/ fails closed (exit ${frc})"
else
  fail=$((fail+1)); echo "FAIL fingerprint: missing hook_defines/ did not fail"
fi

# WP8-F2: empty coverage directory fails; test/stub-only directory stays a NOTE at this layer.
ED="${T}/cov_empty"
mkdir -p "${ED}"
crc=0; python3 "${CU}" "${ED}" > "${ED}.log" 2>&1 || crc=$?
if [[ "${crc}" -ne 0 ]] && grep -q '^FAIL no .gcda' "${ED}.log"; then
  pass=$((pass+1)); echo "PASS coverage union: empty directory fails (exit ${crc})"
else
  fail=$((fail+1)); echo "FAIL coverage union: empty directory did not fail (exit ${crc})"; cat "${ED}.log"
fi
crc=0; python3 "${CU}" "${T}/cov_tests" > "${T}/cov_tests/cu_note.log" 2>&1 || crc=$?
if [[ "${crc}" -eq 0 ]] && grep -q '^NOTE only test/stub' "${T}/cov_tests/cu_note.log"; then
  pass=$((pass+1)); echo "PASS coverage union: test/stub-only directory reports NOTE (exit ${crc})"
else
  fail=$((fail+1)); echo "FAIL coverage union: test/stub-only directory (exit ${crc})"; cat "${T}/cov_tests/cu_note.log"
fi

echo "WP gate self-tests: ${pass} passed, ${fail} failed"
[[ "${fail}" -eq 0 ]]
