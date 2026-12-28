#!/usr/bin/env bash
set -euo pipefail

# Resolve physical (realpath) project root at runtime (no hardcoded absolute paths)
ROOT_DIR="$(cd -P -- "$(dirname -- "$0")/.." && pwd -P)"
OUT_BASE="${ROOT_DIR}/out_host"
ALLOWLIST="${ROOT_DIR}/scripts/cppcheck_allowlist.txt"
KDI1_CI="${KDI1_CI:-${ROOT_DIR}/../ci}"
CI_GATE="${KDI1_CI}/scripts/kdi1_wp_gate.sh"
FR12_CHECKER="${KDI1_CI}/scripts/check_cppcheck_allowlist.py"
FRT_INC_SCRIPT="${KDI1_CI}/scripts/kdi1_freertos_inc.py"

# WP2-FR-21: Fail hard if shared WP gate or FR-12 allowlist checker is missing
if [[ ! -f "${CI_GATE}" ]]; then
  echo "ERROR (WP2-FR-21): shared WP gate not found: ${CI_GATE}" >&2
  exit 1
fi
if [[ ! -f "${FR12_CHECKER}" ]]; then
  echo "ERROR (WP2-FR-21): FR-12 allowlist checker not found: ${FR12_CHECKER}" >&2
  exit 1
fi
if [[ ! -f "${FRT_INC_SCRIPT}" ]]; then
  echo "ERROR: FreeRTOS include resolver not found: ${FRT_INC_SCRIPT}" >&2
  exit 1
fi

# Resolve vendored FreeRTOS-Kernel V11.3.3 headers read-only (fail closed if missing/wrong version)
FRT_INC_OUT="$(python3 "${FRT_INC_SCRIPT}" "${ROOT_DIR}")"
FRT_INC_FLAGS=()
while IFS= read -r _line; do
  if [[ "${_line}" == -I* ]]; then
    FRT_INC_FLAGS+=("${_line}")
  fi
done <<< "${FRT_INC_OUT}"
if [[ "${#FRT_INC_FLAGS[@]}" -eq 0 ]]; then
  echo "ERROR: kdi1_freertos_inc.py returned no -I flags" >&2
  exit 1
fi

# WP2-FR-13: Always remove out_host on exit (success or failure) via shared gate trap
# shellcheck source=/dev/null
source "${CI_GATE}"
kdi1_gate_install_cleanup "${OUT_BASE}"

# Start from a clean output directory on every run
rm -rf "${OUT_BASE}"
mkdir -p "${OUT_BASE}"

# WP2-FR-04: Fail loudly if ARM Cortex-M7 cross toolchain is missing
if ! command -v arm-none-eabi-gcc >/dev/null 2>&1 || ! command -v arm-none-eabi-objdump >/dev/null 2>&1; then
  echo "ERROR: arm-none-eabi-gcc and arm-none-eabi-objdump are required for the Cortex-M7 -O2 RELEASE build" >&2
  exit 1
fi

STRICT_CFLAGS=(
  -std=c11
  -Wall
  -Wextra
  -Werror
  -pedantic
  -Wconversion
  -Wsign-conversion
  -Wshadow
  -Wstrict-prototypes
  -Wmissing-prototypes
  -Wundef
  -Wcast-qual
  -Wcast-align
  -Wdouble-promotion
  -Wformat=2
  -fno-common
  -fstack-usage
)

USER_SRCS=(
  "${ROOT_DIR}/src/safety_ram_sm3.c"
  "${ROOT_DIR}/src/program_flow.c"
  "${ROOT_DIR}/src/watchdog_gate.c"
  "${ROOT_DIR}/src/lv_output.c"
  "${ROOT_DIR}/src/lv_state_machine.c"
  "${ROOT_DIR}/src/safety_ctrl.c"
)

ALL_PROD_SRCS=(
  "${USER_SRCS[@]}"
  "${ROOT_DIR}/src/safety_ctrl_task.c"
)

echo "=== [1/5] Negative & positive compile checks for AC-04 / WP2-ED-24 ==="
NEG_SRC="${OUT_BASE}/ed24_check.c"
printf '#include "safety_ctrl.h"\nint ed24_dummy(void);\nint ed24_dummy(void) { return PLATFORM_IWDG_DEBUG_FREEZE; }\n' > "${NEG_SRC}"

expect_fail() {
  local label="$1"; shift
  if gcc "${STRICT_CFLAGS[@]}" -O0 -I"${ROOT_DIR}/include" -I"${ROOT_DIR}/contracts/include" "$@" -c "${NEG_SRC}" -o "${OUT_BASE}/ed24_fail.o" 2>/dev/null; then
    echo "FAIL: expected compile error for: ${label}" >&2
    exit 1
  else
    echo "PASS (compile rejected as required): ${label}"
  fi
}

expect_pass() {
  local label="$1"; shift
  gcc "${STRICT_CFLAGS[@]}" -O0 -I"${ROOT_DIR}/include" -I"${ROOT_DIR}/contracts/include" "$@" -c "${NEG_SRC}" -o "${OUT_BASE}/ed24_ok.o"
  echo "PASS (compile succeeded): ${label}"
}

expect_fail "RELEASE + PLATFORM_IWDG_DEBUG_FREEZE=1" -DBUILD_PROFILE_RELEASE -DPLATFORM_IWDG_DEBUG_FREEZE=1
expect_fail "No BUILD_PROFILE_* defined"
expect_fail "Both BUILD_PROFILE_DEBUG and BUILD_PROFILE_RELEASE defined" -DBUILD_PROFILE_DEBUG -DBUILD_PROFILE_RELEASE
expect_pass "RELEASE with omitted PLATFORM_IWDG_DEBUG_FREEZE (defaults to 0)" -DBUILD_PROFILE_RELEASE
expect_pass "DEBUG + PLATFORM_IWDG_DEBUG_FREEZE=1" -DBUILD_PROFILE_DEBUG -DPLATFORM_IWDG_DEBUG_FREEZE=1

run_rev_d_variant() {
  local rev_d="$1"
  local build_dir="${OUT_BASE}/revd_${rev_d}"
  rm -rf "${build_dir}"
  mkdir -p "${build_dir}"

  echo ""
  echo "=== [2/5] Host build, tests, line/branch/MCDC coverage (SAFETY_CTRL_BOARD_REV_D=${rev_d}) ==="
  local objs=()
  for src in "${USER_SRCS[@]}"; do
    local base
    base="$(basename "${src}" .c)"
    local obj="${build_dir}/${base}.o"
    gcc "${STRICT_CFLAGS[@]}" -O0 -g \
      -fprofile-arcs -ftest-coverage -fcondition-coverage \
      -DBUILD_PROFILE_DEBUG \
      -DSAFETY_CTRL_BOARD_REV_D="${rev_d}" \
      -DSAFETY_CTRL_TEST_HOOKS \
      -I"${ROOT_DIR}/include" -I"${ROOT_DIR}/contracts/include" -I"${ROOT_DIR}/src" \
      -c "${src}" -o "${obj}"
    objs+=("${obj}")
  done

  gcc "${STRICT_CFLAGS[@]}" -O0 -g \
    -DBUILD_PROFILE_DEBUG \
    -DSAFETY_CTRL_BOARD_REV_D="${rev_d}" \
    -I"${ROOT_DIR}/include" -I"${ROOT_DIR}/contracts/include" -I"${ROOT_DIR}/src" \
    -c "${ROOT_DIR}/src/safety_ctrl_task.c" -o "${build_dir}/safety_ctrl_task.o"

  gcc "${STRICT_CFLAGS[@]}" -O0 -g \
    -DBUILD_PROFILE_DEBUG \
    -DSAFETY_CTRL_BOARD_REV_D="${rev_d}" \
    -I"${ROOT_DIR}/include" -I"${ROOT_DIR}/contracts/include" -I"${ROOT_DIR}/src" -I"${ROOT_DIR}/src/stubs" \
    -c "${ROOT_DIR}/src/stubs/host_stubs.c" -o "${build_dir}/host_stubs.o"

  gcc -std=c11 -O0 -g -I"${ROOT_DIR}/tests/unity" \
    -c "${ROOT_DIR}/tests/unity/unity.c" -o "${build_dir}/unity.o"

  gcc -std=c11 -O0 -g -Wall -Wextra -Werror \
    -DBUILD_PROFILE_DEBUG \
    -DSAFETY_CTRL_BOARD_REV_D="${rev_d}" \
    -DSAFETY_CTRL_TEST_HOOKS \
    -I"${ROOT_DIR}/include" -I"${ROOT_DIR}/contracts/include" -I"${ROOT_DIR}/src" -I"${ROOT_DIR}/src/stubs" -I"${ROOT_DIR}/tests/unity" \
    -c "${ROOT_DIR}/tests/test_safety_ctrl.c" -o "${build_dir}/test_safety_ctrl.o"

  gcc -fprofile-arcs -ftest-coverage \
    "${objs[@]}" "${build_dir}/host_stubs.o" "${build_dir}/unity.o" "${build_dir}/test_safety_ctrl.o" \
    -o "${build_dir}/test_safety_ctrl"

  "${build_dir}/test_safety_ctrl"

  echo "--- gcovr line & branch coverage (REV_D=${rev_d}) ---"
  (
    cd "${ROOT_DIR}"
    gcovr --root "${ROOT_DIR}" --object-directory "${build_dir}" "${build_dir}" \
      --filter "${ROOT_DIR}/src/" \
      --exclude "${ROOT_DIR}/src/stubs/" \
      --exclude "${ROOT_DIR}/src/safety_ctrl_task.c" \
      --txt-metric branch \
      --print-summary \
      --fail-under-line 100 \
      --fail-under-branch 100
  )

  echo "--- clang-tidy with --header-filter (REV_D=${rev_d}) ---"
  clang-tidy \
    --checks='-*,cert-*,bugprone-*,-bugprone-easily-swappable-parameters' \
    --header-filter="^${ROOT_DIR}/(include|src)/.*" \
    --warnings-as-errors='*' \
    "${ALL_PROD_SRCS[@]}" \
    -- -std=c11 -DBUILD_PROFILE_DEBUG -DSAFETY_CTRL_BOARD_REV_D="${rev_d}" \
       -I"${ROOT_DIR}/include" -I"${ROOT_DIR}/contracts/include" -I"${ROOT_DIR}/src"

  echo "--- clang-tidy target config with --header-filter (TARGET_STM32H7, REV_D=${rev_d}) ---"
  clang-tidy \
    --checks='-*,cert-*,bugprone-*,-bugprone-easily-swappable-parameters' \
    --header-filter="^${ROOT_DIR}/(include|src)/.*" \
    --warnings-as-errors='*' \
    "${ALL_PROD_SRCS[@]}" \
    -- -std=c11 -DBUILD_PROFILE_RELEASE -DSAFETY_CTRL_TARGET_STM32H7 -DSAFETY_CTRL_BOARD_REV_D="${rev_d}" \
       -I"${ROOT_DIR}/include" -I"${ROOT_DIR}/contracts/include" -I"${ROOT_DIR}/src"

  echo "--- cppcheck --check-level=exhaustive --addon=misra.py (host, REV_D=${rev_d}) ---"
  cppcheck \
    --enable=all \
    --std=c11 \
    --check-level=exhaustive \
    --inline-suppr \
    --suppress=missingIncludeSystem \
    --suppress=unusedFunction \
    --suppress=unmatchedSuppression \
    --addon=/usr/lib/x86_64-linux-gnu/cppcheck/addons/misra.py \
    -DBUILD_PROFILE_DEBUG \
    -DSAFETY_CTRL_BOARD_REV_D="${rev_d}" \
    -I"${ROOT_DIR}/include" -I"${ROOT_DIR}/contracts/include" -I"${ROOT_DIR}/src" \
    "${ALL_PROD_SRCS[@]}" > "${build_dir}/cppcheck_revd_${rev_d}.txt" 2>&1

  echo "--- cppcheck --check-level=exhaustive --addon=misra.py (TARGET_STM32H7, REV_D=${rev_d}) ---"
  cppcheck \
    --enable=all \
    --std=c11 \
    --check-level=exhaustive \
    --inline-suppr \
    --suppress=missingIncludeSystem \
    --suppress=unusedFunction \
    --suppress=unmatchedSuppression \
    --addon=/usr/lib/x86_64-linux-gnu/cppcheck/addons/misra.py \
    -DBUILD_PROFILE_RELEASE \
    -DSAFETY_CTRL_TARGET_STM32H7 \
    -DSAFETY_CTRL_BOARD_REV_D="${rev_d}" \
    -I"${ROOT_DIR}/include" -I"${ROOT_DIR}/contracts/include" -I"${ROOT_DIR}/src" \
    "${ALL_PROD_SRCS[@]}" > "${build_dir}/cppcheck_target_revd_${rev_d}.txt" 2>&1

  echo "--- clang-tidy TARGET+USE_FREERTOS with --header-filter (REV_D=${rev_d}) ---"
  clang-tidy \
    --checks='-*,cert-*,bugprone-*,-bugprone-easily-swappable-parameters' \
    --header-filter="^${ROOT_DIR}/(include|src)/.*" \
    --warnings-as-errors='*' \
    "${ALL_PROD_SRCS[@]}" \
    -- -std=c11 -DBUILD_PROFILE_RELEASE -DSAFETY_CTRL_TARGET_STM32H7 -DSAFETY_CTRL_USE_FREERTOS -DSAFETY_CTRL_BOARD_REV_D="${rev_d}" \
       -I"${ROOT_DIR}/include" -I"${ROOT_DIR}/contracts/include" -I"${ROOT_DIR}/src" "${FRT_INC_FLAGS[@]}"

  echo "--- cppcheck --check-level=exhaustive --addon=misra.py (TARGET_STM32H7+USE_FREERTOS, REV_D=${rev_d}) ---"
  cppcheck \
    --enable=all \
    --std=c11 \
    --check-level=exhaustive \
    --inline-suppr \
    --suppress=missingIncludeSystem \
    --suppress=unusedFunction \
    --suppress=unmatchedSuppression \
    --suppress='*:*/third_party/*' \
    --suppress='*:*/FreeRTOSConfig.h' \
    --addon=/usr/lib/x86_64-linux-gnu/cppcheck/addons/misra.py \
    -DBUILD_PROFILE_RELEASE \
    -DSAFETY_CTRL_TARGET_STM32H7 \
    -DSAFETY_CTRL_USE_FREERTOS \
    -DSAFETY_CTRL_BOARD_REV_D="${rev_d}" \
    -I"${ROOT_DIR}/include" -I"${ROOT_DIR}/contracts/include" -I"${ROOT_DIR}/src" "${FRT_INC_FLAGS[@]}" \
    "${ALL_PROD_SRCS[@]}" > "${build_dir}/cppcheck_target_freertos_revd_${rev_d}.txt" 2>&1
}

run_rev_d_variant 0
run_rev_d_variant 1

echo ""
echo "=== [3/5] Shared WP gate: FR-12 combined allowlist, DEV cross-check, 100% MCDC, naming sweep, cleanup trap ==="
bash "${CI_GATE}" --wp safety_ctrl --root "${ROOT_DIR}" \
  --allowlist "${ALLOWLIST}" \
  --deviations "${ROOT_DIR}/docs/deviations.md" \
  --dev-prefix DEV-0 \
  --coverage-dir "${OUT_BASE}/revd_0" \
  --coverage-dir "${OUT_BASE}/revd_1" \
  --cppcheck-report "${OUT_BASE}/revd_0/cppcheck_revd_0.txt" \
  --cppcheck-report "${OUT_BASE}/revd_1/cppcheck_revd_1.txt" \
  --cppcheck-report "${OUT_BASE}/revd_0/cppcheck_target_revd_0.txt" \
  --cppcheck-report "${OUT_BASE}/revd_1/cppcheck_target_revd_1.txt" \
  --cppcheck-report "${OUT_BASE}/revd_0/cppcheck_target_freertos_revd_0.txt" \
  --cppcheck-report "${OUT_BASE}/revd_1/cppcheck_target_freertos_revd_1.txt"

echo ""
echo "=== [4/5] Full-tree host -O2 -DBUILD_PROFILE_RELEASE build (REV_D=0 and REV_D=1) ==="
for rev_d in 0 1; do
  rel_dir="${OUT_BASE}/host_rel_revd_${rev_d}"
  mkdir -p "${rel_dir}"
  for src in "${ALL_PROD_SRCS[@]}"; do
    base="$(basename "${src}" .c)"
    gcc "${STRICT_CFLAGS[@]}" -O2 -DBUILD_PROFILE_RELEASE -DSAFETY_CTRL_BOARD_REV_D="${rev_d}" \
      -I"${ROOT_DIR}/include" -I"${ROOT_DIR}/contracts/include" -I"${ROOT_DIR}/src" \
      -c "${src}" -o "${rel_dir}/${base}.o"
  done
  echo "PASS: host -O2 -DBUILD_PROFILE_RELEASE (REV_D=${rev_d}) — 7/7 TUs clean"
done

echo ""
echo "=== [5/5] Full-tree Cortex-M7 -O2 -DBUILD_PROFILE_RELEASE -DSAFETY_CTRL_TARGET_STM32H7 build, FR-01 disasm & FR-26 .su table ==="
M7_FLAGS=(
  -mcpu=cortex-m7
  -mthumb
  -mfpu=fpv5-d16
  -mfloat-abi=hard
  -O2
  -fstack-usage
  -DBUILD_PROFILE_RELEASE
  -DSAFETY_CTRL_TARGET_STM32H7
)
for rev_d in 0 1; do
  m7_dir="${OUT_BASE}/m7_rel_revd_${rev_d}"
  mkdir -p "${m7_dir}"
  for src in "${ALL_PROD_SRCS[@]}"; do
    base="$(basename "${src}" .c)"
    arm-none-eabi-gcc "${STRICT_CFLAGS[@]}" "${M7_FLAGS[@]}" -DSAFETY_CTRL_BOARD_REV_D="${rev_d}" \
      -I"${ROOT_DIR}/include" -I"${ROOT_DIR}/contracts/include" -I"${ROOT_DIR}/src" \
      -c "${src}" -o "${m7_dir}/${base}.o"
  done
  echo "PASS: Cortex-M7 -O2 RELEASE (REV_D=${rev_d}) — 7/7 TUs clean"
  echo "--- Cortex-M7 -O2 stack usage (.su, REV_D=${rev_d}, WP2-FR-26) ---"
  cat "${m7_dir}"/*.su | sort -k2,2nr
done

# FR-01 verification: confirm lv_output_regs_set and lv_output_regs_init_safe have ZERO writes to GPIOD->ODR (#20)
M7_DISASM="$(arm-none-eabi-objdump -d "${OUT_BASE}/m7_rel_revd_1/lv_output.o")"
if echo "${M7_DISASM}" | awk '/^[0-9a-f]+ <lv_output_regs_set>:/,/^$/' | grep -Eq "str.*#20\]"; then
  echo "FAIL (WP2-FR-01): lv_output_regs_set writes GPIOD->ODR (#20) on target!" >&2
  exit 1
fi
if echo "${M7_DISASM}" | awk '/^[0-9a-f]+ <lv_output_regs_init_safe>:/,/^$/' | grep -Eq "str.*#20\]"; then
  echo "FAIL (WP2-FR-01): lv_output_regs_init_safe writes GPIOD->ODR (#20) on target!" >&2
  exit 1
fi
# WP2-L4-02 (TSR-02): confirm lv_output_set calls bsp_svc_call with 0xC0 (#192) and has ZERO direct GPIOD stores
LV_SET_DISASM="$(echo "${M7_DISASM}" | awk '/^[0-9a-f]+ <lv_output_set>:/,/^$/')"
if echo "${LV_SET_DISASM}" | grep -Eq "\bstr"; then
  echo "FAIL (WP2-L4-02): lv_output_set performs direct store on target!" >&2
  exit 1
fi
if ! echo "${LV_SET_DISASM}" | grep -Eq "<bsp_svc_call>" || ! echo "${LV_SET_DISASM}" | grep -Eq "#192|0xc0"; then
  echo "FAIL (WP2-L4-02): lv_output_set does not call bsp_svc_call(0xC0)!" >&2
  exit 1
fi
# WP2-L5-01 (TSR-02): confirm lv_output_verify_config calls bsp_svc_call with 0xCA (#202) and has ZERO direct GPIOD loads
LV_VER_DISASM="$(echo "${M7_DISASM}" | awk '/^[0-9a-f]+ <lv_output_verify_config>:/,/^$/')"
if echo "${LV_VER_DISASM}" | grep -Eiq "58020c00|\bldr"; then
  echo "FAIL (WP2-L5-01): lv_output_verify_config performs direct GPIOD load on target!" >&2
  exit 1
fi
if ! echo "${LV_VER_DISASM}" | grep -Eq "<bsp_svc_call>" || ! echo "${LV_VER_DISASM}" | grep -Eq "#202|0xca"; then
  echo "FAIL (WP2-L5-01): lv_output_verify_config does not call bsp_svc_call(0xCA)!" >&2
  exit 1
fi
# WP2-L4-01: confirm .safety_ctrl_data (<2048 B) and .safety_snapshot (<512 B) emitted and non-empty
SC_DATA_HEX="$(arm-none-eabi-objdump -h "${OUT_BASE}/m7_rel_revd_1/safety_ctrl.o" | awk '$2==".safety_ctrl_data"{print $3}')"
SC_SNAP_HEX="$(arm-none-eabi-objdump -h "${OUT_BASE}/m7_rel_revd_1/safety_ctrl.o" | awk '$2==".safety_snapshot"{print $3}')"
SC_DATA_SZ=$((16#${SC_DATA_HEX:-0}))
SC_SNAP_SZ=$((16#${SC_SNAP_HEX:-0}))
if [[ "${SC_DATA_SZ}" -le 0 || "${SC_DATA_SZ}" -ge 2048 || "${SC_SNAP_SZ}" -le 0 || "${SC_SNAP_SZ}" -ge 512 ]]; then
  echo "FAIL (WP2-L4-01): bad MPU section sizes .safety_ctrl_data=${SC_DATA_SZ}B .safety_snapshot=${SC_SNAP_SZ}B" >&2
  exit 1
fi
echo "PASS (WP2-FR-01/L4-01/L4-02/L5-01): BSRR-only regs_set, lv_output_set->SVC(0xC0), lv_output_verify_config->SVC(0xCA), .safety_ctrl_data=${SC_DATA_SZ}B (<2048), .safety_snapshot=${SC_SNAP_SZ}B (<512)"
echo "=== All host, coverage, MCDC, FR-12, DEV cross-check, clang-tidy, cppcheck, M7 -O2 RELEASE & .su gates passed ==="
