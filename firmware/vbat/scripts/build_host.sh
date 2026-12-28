#!/usr/bin/env bash
set -euo pipefail

# KDI-1 WP3 VBAT gate (Phase A skeleton). Works from any cwd.
ROOT_DIR="$(cd -P -- "$(dirname -- "$0")/.." && pwd -P)"
KDI1_TOOLS="$(cd -P -- "${ROOT_DIR}/../tools" && pwd -P)"
HEAVY_SH="${KDI1_TOOLS}/heavy.sh"
OUT_BASE="${ROOT_DIR}/out_host"
ALLOWLIST="${ROOT_DIR}/scripts/cppcheck_allowlist.txt"
# Test-hook / host-test defines used by WP3 (for the shared gate RELEASE negative compile).
TEST_HOOK_DEFINES=(KDI1_TEST_HOOKS VBAT_TEST_HOOKS)
# Shared WP gate from WP8 (Lead ask-54txai). Hard dependency on ../ci/scripts.
KDI1_CI="${KDI1_CI:-${ROOT_DIR}/../ci}"
CI_GATE="${KDI1_CI}/scripts/kdi1_wp_gate.sh"
if [[ ! -f "${CI_GATE}" ]]; then echo "ERROR: shared WP gate not found: ${CI_GATE}" >&2; exit 1; fi
if [[ ! -f "${KDI1_CI}/scripts/check_cppcheck_allowlist.py" ]]; then echo "ERROR: FR-12 checker not found" >&2; exit 1; fi

# shellcheck source=/dev/null
source "${CI_GATE}"
kdi1_gate_install_cleanup "${OUT_BASE}"   # trap 'rm -rf out_host' EXIT, checked by the shared gate
cleanup_cmake() { rm -rf "${ROOT_DIR}/build_cmake_host" "${ROOT_DIR}/build_cmake_m7"; }
trap 'cleanup_cmake; rm -rf -- "${OUT_BASE}"' EXIT

[[ -x "${HEAVY_SH}" ]] || { echo "ERROR: ../tools/heavy.sh missing" >&2; exit 1; }
command -v arm-none-eabi-gcc >/dev/null 2>&1 || { echo "ERROR: arm-none-eabi-gcc required" >&2; exit 1; }
command -v cmake >/dev/null 2>&1 || { echo "ERROR: cmake required" >&2; exit 1; }

rm -rf "${OUT_BASE}"
mkdir -p "${OUT_BASE}"
: > "${OUT_BASE}/allow_used.txt"

STRICT_CFLAGS=(
  -std=c11 -Wall -Wextra -Werror -pedantic
  -Wconversion -Wsign-conversion -Wshadow
  -Wstrict-prototypes -Wmissing-prototypes
  -Wundef -Wcast-qual -Wcast-align
  -Wdouble-promotion -Wformat=2
  -fno-common -fstack-usage
)

INC=(
  -I"${ROOT_DIR}/include"
  -I"${ROOT_DIR}/src"
  -I"${ROOT_DIR}/contracts/include"
  -I"${ROOT_DIR}/contracts/frozen"
)

SRCS=(
  "${ROOT_DIR}/src/vbat_scale.c"
  "${ROOT_DIR}/src/vbat_snapshot.c"
  "${ROOT_DIR}/src/vbat_core.c"
  "${ROOT_DIR}/src/drv_adc.c"
  "${ROOT_DIR}/src/drv_adc_run.c"
)

echo "=== [1/7] Public header compile checks ==="
for hdr in vbat.h drv_adc.h; do
  for rev in 0 1; do
    printf '#include "%s"\nint hdr_chk(void);\nint hdr_chk(void) { return 0; }\n' "${hdr}" > "${OUT_BASE}/hdr.c"
    gcc "${STRICT_CFLAGS[@]}" -DBUILD_PROFILE_RELEASE -DKDI1_BOARD_REV_D="${rev}" "${INC[@]}" \
      -c "${OUT_BASE}/hdr.c" -o "${OUT_BASE}/hdr.o"
  done
done
for hdr in vbat_telemetry_if.h vbat_if.h; do
  printf '#include "%s"\nint hdr_chk(void);\nint hdr_chk(void) { return 0; }\n' "${hdr}" > "${OUT_BASE}/hdr.c"
  gcc "${STRICT_CFLAGS[@]}" -DBUILD_PROFILE_RELEASE "${INC[@]}" -c "${OUT_BASE}/hdr.c" -o "${OUT_BASE}/hdr.o"
done
printf '#include "revd_if.h"\nint hdr_chk(void);\nint hdr_chk(void) { return 0; }\n' > "${OUT_BASE}/hdr.c"
gcc "${STRICT_CFLAGS[@]}" -DBUILD_PROFILE_RELEASE -DSAFETY_CTRL_BOARD_REV_D=1 "${INC[@]}" -c "${OUT_BASE}/hdr.c" -o "${OUT_BASE}/hdr.o"
printf '#include "vbat.h"\nint hdr_chk(void);\nint hdr_chk(void) { return 0; }\n' > "${OUT_BASE}/hdr.c"
if gcc "${STRICT_CFLAGS[@]}" -DBUILD_PROFILE_RELEASE -DKDI1_BOARD_REV_D=1 -DSAFETY_CTRL_BOARD_REV_D=0 "${INC[@]}" -c "${OUT_BASE}/hdr.c" -o "${OUT_BASE}/hdr.o" 2>/dev/null; then
  echo "FAIL: revision mismatch not rejected" >&2; exit 1
fi
echo "PASS: public headers compile clean (REV_D=0/1); revision mismatch rejected"

# WP2-FR-12: fixed-string allowlist keyed to file + rule + line
check_cppcheck_allowlist() {
  local rev_d="$1" raw_out="$2" undocumented=0 documented=0
  local re='^([^:]+):([0-9]+):[0-9]+: (error|warning|style|performance|portability|information): .*\[([^]]+)\]$'
  while IFS= read -r line; do
    [[ -z "${line}" ]] && continue
    local rel="${line#${ROOT_DIR}/}"
    if [[ "${rel}" =~ ${re} ]]; then
      local fpath="${BASH_REMATCH[1]}" fline="${BASH_REMATCH[2]}" sev="${BASH_REMATCH[3]}" cid="${BASH_REMATCH[4]}"
      [[ "${cid}" == "checkersReport" ]] && continue
      if [[ "${sev}" == "error" || "${sev}" == "warning" ]]; then
        echo "FAIL (cppcheck ${sev}): ${rel}" >&2; undocumented=$((undocumented + 1)); continue
      fi
      local matched=0
      while IFS='|' read -r dev_id a_file a_rule a_loc; do
        dev_id="${dev_id#"${dev_id%%[![:space:]]*}"}"
        [[ -z "${dev_id}" || "${dev_id}" == "#"* ]] && continue
        a_file="$(echo "${a_file}" | xargs)"; a_rule="$(echo "${a_rule}" | xargs)"; a_loc="$(echo "${a_loc}" | xargs)"
        if [[ "${a_file}" == "${fpath}" && "${a_rule}" == "${cid}" && "${a_loc}" == "${fline}" ]]; then matched=1; echo "${a_file}|${a_rule}|${a_loc}" >> "${OUT_BASE}/allow_used.txt"; break; fi
      done < "${ALLOWLIST}"
      if [[ "${matched}" -eq 1 ]]; then documented=$((documented + 1)); else
        echo "FAIL (undocumented cppcheck finding): ${rel}" >&2; undocumented=$((undocumented + 1)); fi
    fi
  done <<< "${raw_out}"
  echo "cppcheck summary (REV_D=${rev_d}): ${documented} documented, ${undocumented} undocumented/error"
  [[ "${undocumented}" -eq 0 ]] || exit 1
}

run_variant() {
  local rev_d="$1"
  local bd="${OUT_BASE}/revd_${rev_d}"
  mkdir -p "${bd}"
  echo ""
  echo "=== [2/7] Host build, Unity tests, coverage (KDI1_BOARD_REV_D=${rev_d}) ==="
  local objs=()
  for src in "${SRCS[@]}"; do
    local b; b="$(basename "${src}" .c)"
    gcc "${STRICT_CFLAGS[@]}" -O0 -g -fprofile-arcs -ftest-coverage -fcondition-coverage \
      -DBUILD_PROFILE_DEBUG -DKDI1_TEST_HOOKS -DKDI1_BOARD_REV_D="${rev_d}" "${INC[@]}" -c "${src}" -o "${bd}/${b}.o"
    objs+=("${bd}/${b}.o")
  done
  gcc -std=c11 -O0 -g -I"${ROOT_DIR}/tests/unity" -c "${ROOT_DIR}/tests/unity/unity.c" -o "${bd}/unity.o"
  gcc "${STRICT_CFLAGS[@]}" -O0 -g -DBUILD_PROFILE_DEBUG -DKDI1_TEST_HOOKS -DKDI1_BOARD_REV_D="${rev_d}" \
    "${INC[@]}" -I"${ROOT_DIR}/tests/unity" -c "${ROOT_DIR}/tests/test_vbat.c" -o "${bd}/test_vbat.o"
  gcc "${STRICT_CFLAGS[@]}" -O0 -g -fprofile-arcs -ftest-coverage -fcondition-coverage \
    -DBUILD_PROFILE_DEBUG -DKDI1_BOARD_REV_D="${rev_d}" "${INC[@]}" -I"${ROOT_DIR}/tests" \
    -c "${ROOT_DIR}/tests/fake_adc_hw.c" -o "${bd}/fake_adc_hw.o"
  gcc "${STRICT_CFLAGS[@]}" -O0 -g -DBUILD_PROFILE_DEBUG -DKDI1_BOARD_REV_D="${rev_d}" "${INC[@]}" -I"${ROOT_DIR}/tests" \
    -c "${ROOT_DIR}/tests/vbat_bsp_stub.c" -o "${bd}/vbat_bsp_stub.o"
  gcc -fprofile-arcs -ftest-coverage "${objs[@]}" "${bd}/fake_adc_hw.o" "${bd}/vbat_bsp_stub.o" "${bd}/unity.o" "${bd}/test_vbat.o" -o "${bd}/test_vbat"
  "${bd}/test_vbat"

  echo "--- drv_adc driver tests with host fake (REV_D=${rev_d}) ---"
  gcc "${STRICT_CFLAGS[@]}" -O0 -g -fprofile-arcs -ftest-coverage -fcondition-coverage     -DBUILD_PROFILE_DEBUG -DKDI1_BOARD_REV_D="${rev_d}" "${INC[@]}" -I"${ROOT_DIR}/tests"     -c "${ROOT_DIR}/tests/fake_adc_hw.c" -o "${bd}/fake_adc_hw.o"
  gcc "${STRICT_CFLAGS[@]}" -O0 -g -DBUILD_PROFILE_DEBUG -DKDI1_BOARD_REV_D="${rev_d}"     "${INC[@]}" -I"${ROOT_DIR}/tests" -I"${ROOT_DIR}/tests/unity"     -c "${ROOT_DIR}/tests/test_drv_adc_run.c" -o "${bd}/test_drv_adc_run.o"
  gcc -fprofile-arcs -ftest-coverage "${objs[@]}" "${bd}/fake_adc_hw.o" "${bd}/vbat_bsp_stub.o" "${bd}/unity.o"     "${bd}/test_drv_adc_run.o" -o "${bd}/test_drv_adc_run"
  "${bd}/test_drv_adc_run"

  echo "--- gcovr line & branch (REV_D=${rev_d}) ---"
  ( cd "${ROOT_DIR}" && gcovr --root "${ROOT_DIR}" --object-directory "${bd}" "${bd}" \
      --filter "${ROOT_DIR}/src/" --txt-metric branch --print-summary \
      --fail-under-line 100 --fail-under-branch 100 )

  echo "--- gcov -b -g MCDC (REV_D=${rev_d}) ---"
  (
    cd "${bd}"
    mcdc_fail=0
    for src in "${SRCS[@]}"; do
      b="$(basename "${src}" .c)"
      rep="$(gcov -b -g "${b}.o")"
      echo "${rep}" | grep -E "File '.*src/|Lines executed:|Branches executed:|Condition outcomes covered:"
      if echo "${rep}" | grep -E "Condition outcomes covered:" | grep -vq "100.00%"; then mcdc_fail=1; fi
      # WP3-05: a missing condition-coverage line is a failure unless the file has no branches.
      if ! echo "${rep}" | grep -q "Condition outcomes covered:"; then
        if echo "${rep}" | grep -q "Branches executed:"; then
          echo "FAIL: condition coverage missing for ${b} (REV_D=${rev_d}); -fcondition-coverage required" >&2; mcdc_fail=1
        else
          echo "note: ${b} has no branches (MCDC n/a)"
        fi
      fi
    done
    rm -f ./*.gcov
    [[ "${mcdc_fail}" -eq 0 ]] || { echo "FAIL: MCDC below 100% (REV_D=${rev_d})" >&2; exit 1; }
  )

  echo "--- clang-tidy (REV_D=${rev_d}) ---"
  clang-tidy --checks='-*,cert-*,bugprone-*,-bugprone-easily-swappable-parameters' \
    --header-filter="^${ROOT_DIR}/(include|src)/.*" --warnings-as-errors='*' \
    "${SRCS[@]}" "${ROOT_DIR}/src/drv_adc_hw_target.c" -- -std=c11 -DBUILD_PROFILE_DEBUG -DKDI1_BOARD_REV_D="${rev_d}" "${INC[@]}"

  echo "--- cppcheck exhaustive + misra via heavy.sh (REV_D=${rev_d}) ---"
  local cpp_out
  cpp_out="$("${HEAVY_SH}" cppcheck --enable=all --std=c11 --check-level=exhaustive --inline-suppr \
    --suppress=missingIncludeSystem --suppress=unusedFunction --suppress=unmatchedSuppression \
    --addon=/usr/lib/x86_64-linux-gnu/cppcheck/addons/misra.py \
    -DBUILD_PROFILE_DEBUG -DKDI1_BOARD_REV_D="${rev_d}" "${INC[@]}" "${SRCS[@]}" "${ROOT_DIR}/src/drv_adc_hw_target.c" 2>&1)"
  printf "%s\n" "${cpp_out}" > "${bd}/cppcheck_revd_${rev_d}.txt"
  check_cppcheck_allowlist "${rev_d}" "${cpp_out}"
}

run_variant 0
run_variant 1

# WP3-04: stale allowlist entries and DEV-3xx cross-check against docs/deviations.md.
echo ""
echo "=== allowlist hygiene ==="
stale=0
while IFS='|' read -r dev_id a_file a_rule a_loc; do
  dev_id="$(echo "${dev_id}" | xargs)"
  [[ -z "${dev_id}" || "${dev_id}" == "#"* ]] && continue
  a_file="$(echo "${a_file}" | xargs)"; a_rule="$(echo "${a_rule}" | xargs)"; a_loc="$(echo "${a_loc}" | xargs)"
  if ! grep -qxF "${a_file}|${a_rule}|${a_loc}" "${OUT_BASE}/allow_used.txt"; then
    echo "FAIL: stale allowlist entry: ${dev_id} | ${a_file} | ${a_rule} | ${a_loc}" >&2; stale=1
  fi
  if ! grep -q "^| ${dev_id} " "${ROOT_DIR}/docs/deviations.md"; then
    echo "FAIL: allowlist DEV id ${dev_id} not in docs/deviations.md" >&2; stale=1
  fi
done < "${ALLOWLIST}"
[[ "${stale}" -eq 0 ]] || exit 1
echo "PASS: no stale allowlist entries; all DEV ids documented"

echo ""
echo "=== [3/7] Host -O2 RELEASE (REV_D=0/1) ==="
for rev_d in 0 1; do
  d="${OUT_BASE}/host_rel_${rev_d}"; mkdir -p "${d}"
  for src in "${SRCS[@]}"; do
    b="$(basename "${src}" .c)"
    gcc "${STRICT_CFLAGS[@]}" -O2 -DBUILD_PROFILE_RELEASE -DKDI1_BOARD_REV_D="${rev_d}" "${INC[@]}" -c "${src}" -o "${d}/${b}.o"
  done
  echo "PASS: host -O2 RELEASE REV_D=${rev_d}"
done

echo ""
echo "=== [4/7] Cortex-M7 -O2 RELEASE via heavy.sh (REV_D=0/1) ==="
M7=(-mcpu=cortex-m7 -mthumb -mfpu=fpv5-d16 -mfloat-abi=hard -O2 -DBUILD_PROFILE_RELEASE)
for rev_d in 0 1; do
  d="${OUT_BASE}/m7_rel_${rev_d}"; mkdir -p "${d}"
  for src in "${SRCS[@]}"; do
    b="$(basename "${src}" .c)"
    "${HEAVY_SH}" arm-none-eabi-gcc "${STRICT_CFLAGS[@]}" "${M7[@]}" -DKDI1_BOARD_REV_D="${rev_d}" "${INC[@]}" -c "${src}" -o "${d}/${b}.o"
  done
  "${HEAVY_SH}" arm-none-eabi-gcc "${STRICT_CFLAGS[@]}" "${M7[@]}" -DKDI1_BOARD_REV_D="${rev_d}" "${INC[@]}"     -c "${ROOT_DIR}/src/drv_adc_hw_target.c" -o "${d}/drv_adc_hw_target.o"
  echo "PASS: Cortex-M7 -O2 RELEASE REV_D=${rev_d}"
done

# Test hooks (KDI1_TEST_HOOKS) must be absent from every M7 RELEASE object and from the CMake M7 library.
echo ""
echo "=== test-hook absence in M7 RELEASE (nm) ==="
HOOK_RE='\bvbat_test_[A-Za-z0-9_]*|\bs_tear_(safety|tel|cal|revd)\b|\btear_take\b'
for rev_d in 0 1; do
  d="${OUT_BASE}/m7_rel_${rev_d}"
  found="$(arm-none-eabi-nm "${d}"/*.o | grep -E "${HOOK_RE}" || true)"
  if [[ -n "${found}" ]]; then echo "${found}"; echo "FAIL: test hook symbols in M7 RELEASE objects REV_D=${rev_d}" >&2; exit 1; fi
  echo "PASS: no vbat_test_* / s_tear_* / tear_take symbols in M7 RELEASE objects REV_D=${rev_d} ($(ls "${d}"/*.o | wc -l) objects)"
done
# Negative compile check: RELEASE + KDI1_TEST_HOOKS must be rejected by the #error guard.
# Hook TUs (production sources that include the hook declarations) plus every host-only TU
# (tests/*.c and stubs, excluding vendored Unity). Each must fail with its own #error guard.
HOOK_TUS=("${ROOT_DIR}/src/vbat_core.c" "${ROOT_DIR}/src/vbat_scale.c" "${ROOT_DIR}/src/vbat_snapshot.c")
HOST_ONLY_TUS=("${ROOT_DIR}/tests/fake_adc_hw.c" "${ROOT_DIR}/tests/vbat_bsp_stub.c"
               "${ROOT_DIR}/tests/test_vbat.c" "${ROOT_DIR}/tests/test_drv_adc_run.c")
for hook_def in "${TEST_HOOK_DEFINES[@]}"; do
  for tu in "${HOOK_TUS[@]}" "${HOST_ONLY_TUS[@]}"; do
    rel="${tu#"${ROOT_DIR}/"}"
    if gcc "${STRICT_CFLAGS[@]}" -DBUILD_PROFILE_RELEASE "-D${hook_def}" -DKDI1_BOARD_REV_D=1 "${INC[@]}" \
         -I"${ROOT_DIR}/tests" -I"${ROOT_DIR}/tests/unity" \
         -c "${tu}" -o "${OUT_BASE}/hook_guard.o" 2>"${OUT_BASE}/hook_guard.log" || ! grep -q '#error' "${OUT_BASE}/hook_guard.log"; then
      echo "FAIL: ${rel} compiled with RELEASE + ${hook_def} (missing own #error guard)" >&2; exit 1
    fi
    echo "PASS: ${rel} rejected RELEASE + ${hook_def} by #error"
  done
done

echo ""
echo "=== [5/7] CMake host + CMake M7 ==="
for rev_d in 0 1; do
  cmake -S "${ROOT_DIR}" -B "${ROOT_DIR}/build_cmake_host" -G Ninja -DKDI1_BOARD_REV_D="${rev_d}" > "${OUT_BASE}/cmake_host_${rev_d}.log"
  cmake --build "${ROOT_DIR}/build_cmake_host" >> "${OUT_BASE}/cmake_host_${rev_d}.log"
  ctest --test-dir "${ROOT_DIR}/build_cmake_host" --output-on-failure >> "${OUT_BASE}/cmake_host_${rev_d}.log"
  rm -rf "${ROOT_DIR}/build_cmake_host"
  "${HEAVY_SH}" cmake -S "${ROOT_DIR}" -B "${ROOT_DIR}/build_cmake_m7" -G Ninja \
    -DCMAKE_TOOLCHAIN_FILE="${ROOT_DIR}/cmake/arm-none-eabi.cmake" -DKDI1_BOARD_REV_D="${rev_d}" > "${OUT_BASE}/cmake_m7_${rev_d}.log"
  "${HEAVY_SH}" cmake --build "${ROOT_DIR}/build_cmake_m7" >> "${OUT_BASE}/cmake_m7_${rev_d}.log"
  m7lib="$(find "${ROOT_DIR}/build_cmake_m7" -name 'libkdi1_vbat.a' | head -n1)"
  [[ -n "${m7lib}" ]] || { echo "FAIL: CMake M7 library not found REV_D=${rev_d}" >&2; exit 1; }
  if arm-none-eabi-nm "${m7lib}" | grep -qE "${HOOK_RE}"; then echo "FAIL: test hook symbols in CMake M7 library REV_D=${rev_d}" >&2; exit 1; fi
  echo "PASS: no test hook symbols in CMake M7 library REV_D=${rev_d}"
  rm -rf "${ROOT_DIR}/build_cmake_m7"
  echo "PASS: CMake host tests + CMake M7 library REV_D=${rev_d}"
done

echo ""
echo "=== [6/7] Naming sweep ==="
sweep_rc=0
# Pattern assembled from parts so this script does not match itself; generated output is excluded.
SW_M="m""c"
SW_H="/ho""me"
SW_W="/work""space"
SW_S="sand""-data"
SWEEP_PAT="stein""metz|steen""metz|${SW_M}0|${SW_M}_if|\\b${SW_M}_|\\b${SW_M}\\b|ava""lanche|${SW_H}/box|${SW_W}|${SW_S}"
hits="$(cd "${ROOT_DIR}" && rg --hidden -i -g '!out_host/**' -g '!build_cmake_*/**' "${SWEEP_PAT}" .)" || sweep_rc=$?
if [[ "${sweep_rc}" -eq 0 ]]; then echo "${hits}"; echo "FAIL: naming sweep hits" >&2; exit 1; fi
if [[ "${sweep_rc}" -ne 1 ]]; then echo "FAIL: rg error ${sweep_rc}" >&2; exit 1; fi
echo "PASS: naming sweep 0 hits"

echo ""
echo ""
echo "=== [7/8] Shared WP gate (ci/scripts/kdi1_wp_gate.sh) ==="
bash "${CI_GATE}" --wp vbat --root "${ROOT_DIR}"   --allowlist "${ALLOWLIST}"   --deviations "${ROOT_DIR}/docs/deviations.md"   --dev-prefix DEV-3   --coverage-dir "${OUT_BASE}/revd_0"   --coverage-dir "${OUT_BASE}/revd_1"   --cppcheck-report "${OUT_BASE}/revd_0/cppcheck_revd_0.txt"   --cppcheck-report "${OUT_BASE}/revd_1/cppcheck_revd_1.txt"

echo ""
echo "=== [8/8] WP3 gate passed ==="
