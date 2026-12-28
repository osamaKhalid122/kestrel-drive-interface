#!/usr/bin/env bash
set -euo pipefail

# Resolve physical (realpath) project root at runtime (no hardcoded absolute paths)
ROOT_DIR="$(cd -P -- "$(dirname -- "$0")/.." && pwd -P)"
OUT_BASE="${ROOT_DIR}/out_host"
ALLOWLIST="${ROOT_DIR}/scripts/cppcheck_allowlist.txt"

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
  if gcc "${STRICT_CFLAGS[@]}" -O0 -I"${ROOT_DIR}/include" "$@" -c "${NEG_SRC}" -o "${OUT_BASE}/ed24_fail.o" 2>/dev/null; then
    echo "FAIL: expected compile error for: ${label}" >&2
    exit 1
  else
    echo "PASS (compile rejected as required): ${label}"
  fi
}

expect_pass() {
  local label="$1"; shift
  gcc "${STRICT_CFLAGS[@]}" -O0 -I"${ROOT_DIR}/include" "$@" -c "${NEG_SRC}" -o "${OUT_BASE}/ed24_ok.o"
  echo "PASS (compile succeeded): ${label}"
}

expect_fail "RELEASE + PLATFORM_IWDG_DEBUG_FREEZE=1" -DBUILD_PROFILE_RELEASE -DPLATFORM_IWDG_DEBUG_FREEZE=1
expect_fail "No BUILD_PROFILE_* defined"
expect_fail "Both BUILD_PROFILE_DEBUG and BUILD_PROFILE_RELEASE defined" -DBUILD_PROFILE_DEBUG -DBUILD_PROFILE_RELEASE
expect_pass "RELEASE with omitted PLATFORM_IWDG_DEBUG_FREEZE (defaults to 0)" -DBUILD_PROFILE_RELEASE
expect_pass "DEBUG + PLATFORM_IWDG_DEBUG_FREEZE=1" -DBUILD_PROFILE_DEBUG -DPLATFORM_IWDG_DEBUG_FREEZE=1

check_cppcheck_allowlist() {
  local rev_d="$1"
  local raw_out="$2"
  local undocumented=0
  local documented=0
  while IFS= read -r line; do
    [[ -z "${line}" ]] && continue
    # Strip ROOT_DIR prefix to relative path
    local rel="${line#${ROOT_DIR}/}"
    # Match diagnostic lines: path:line:col: severity: msg [id]
    local re='^([^:]+):[0-9]+:[0-9]+: (error|warning|style|performance|portability): .*\[([^]]+)\]$'
    if [[ "${rel}" =~ ${re} ]]; then
      local fpath="${BASH_REMATCH[1]}"
      local sev="${BASH_REMATCH[2]}"
      local cid="${BASH_REMATCH[3]}"
      if [[ "${sev}" == "error" || "${sev}" == "warning" ]]; then
        echo "FAIL (cppcheck ${sev}): ${rel}" >&2
        undocumented=$((undocumented + 1))
      elif grep -Eq "^DEV-[0-9]+[[:space:]]*\|[[:space:]]*${fpath}[[:space:]]*\|[[:space:]]*${cid}[[:space:]]*$" "${ALLOWLIST}"; then
        documented=$((documented + 1))
      else
        echo "FAIL (undocumented cppcheck finding): ${rel}" >&2
        undocumented=$((undocumented + 1))
      fi
    fi
  done <<< "${raw_out}"
  echo "cppcheck summary (REV_D=${rev_d}): ${documented} documented (allowlisted by DEV-001..DEV-004), ${undocumented} undocumented/error"
  if [[ "${undocumented}" -ne 0 ]]; then
    exit 1
  fi
}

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
      -I"${ROOT_DIR}/include" -I"${ROOT_DIR}/src" \
      -c "${src}" -o "${obj}"
    objs+=("${obj}")
  done

  gcc "${STRICT_CFLAGS[@]}" -O0 -g \
    -DBUILD_PROFILE_DEBUG \
    -DSAFETY_CTRL_BOARD_REV_D="${rev_d}" \
    -I"${ROOT_DIR}/include" -I"${ROOT_DIR}/src" \
    -c "${ROOT_DIR}/src/safety_ctrl_task.c" -o "${build_dir}/safety_ctrl_task.o"

  gcc "${STRICT_CFLAGS[@]}" -O0 -g \
    -DBUILD_PROFILE_DEBUG \
    -DSAFETY_CTRL_BOARD_REV_D="${rev_d}" \
    -I"${ROOT_DIR}/include" -I"${ROOT_DIR}/src" -I"${ROOT_DIR}/src/stubs" \
    -c "${ROOT_DIR}/src/stubs/host_stubs.c" -o "${build_dir}/host_stubs.o"

  gcc -std=c11 -O0 -g -I"${ROOT_DIR}/tests/unity" \
    -c "${ROOT_DIR}/tests/unity/unity.c" -o "${build_dir}/unity.o"

  gcc -std=c11 -O0 -g -Wall -Wextra -Werror \
    -DBUILD_PROFILE_DEBUG \
    -DSAFETY_CTRL_BOARD_REV_D="${rev_d}" \
    -DSAFETY_CTRL_TEST_HOOKS \
    -I"${ROOT_DIR}/include" -I"${ROOT_DIR}/src" -I"${ROOT_DIR}/src/stubs" -I"${ROOT_DIR}/tests/unity" \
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

  echo "--- gcov -b -g MCDC coverage per module (REV_D=${rev_d}) ---"
  (
    cd "${build_dir}"
    for src in "${USER_SRCS[@]}"; do
      local base
      base="$(basename "${src}" .c)"
      gcov -b -g "${base}.o" | grep -E "File '|Lines executed:|Branches executed:|Condition outcomes covered:" || true
    done
    rm -f ./*.gcov
  )

  echo "--- clang-tidy with --header-filter (REV_D=${rev_d}) ---"
  clang-tidy \
    --checks='-*,cert-*,bugprone-*,-bugprone-easily-swappable-parameters' \
    --header-filter="^${ROOT_DIR}/(include|src)/.*" \
    --warnings-as-errors='*' \
    "${ALL_PROD_SRCS[@]}" \
    -- -std=c11 -DBUILD_PROFILE_DEBUG -DSAFETY_CTRL_BOARD_REV_D="${rev_d}" \
       -I"${ROOT_DIR}/include" -I"${ROOT_DIR}/src"

  echo "--- cppcheck --check-level=exhaustive --addon=misra.py (REV_D=${rev_d}) ---"
  local cpp_out
  cpp_out="$(cppcheck \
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
    -I"${ROOT_DIR}/include" -I"${ROOT_DIR}/src" \
    "${ALL_PROD_SRCS[@]}" 2>&1)"
  check_cppcheck_allowlist "${rev_d}" "${cpp_out}"
}

run_rev_d_variant 0
run_rev_d_variant 1

echo ""
echo "=== [3/5] Full-tree host -O2 -DBUILD_PROFILE_RELEASE build (REV_D=0 and REV_D=1) ==="
for rev_d in 0 1; do
  rel_dir="${OUT_BASE}/host_rel_revd_${rev_d}"
  mkdir -p "${rel_dir}"
  for src in "${ALL_PROD_SRCS[@]}"; do
    base="$(basename "${src}" .c)"
    gcc "${STRICT_CFLAGS[@]}" -O2 -DBUILD_PROFILE_RELEASE -DSAFETY_CTRL_BOARD_REV_D="${rev_d}" \
      -I"${ROOT_DIR}/include" -I"${ROOT_DIR}/src" \
      -c "${src}" -o "${rel_dir}/${base}.o"
  done
  echo "PASS: host -O2 -DBUILD_PROFILE_RELEASE (REV_D=${rev_d}) — 7/7 TUs clean"
done

echo ""
echo "=== [4/5] Full-tree Cortex-M7 -O2 -DBUILD_PROFILE_RELEASE -DSAFETY_CTRL_TARGET_STM32H7 build & FR-01 disassembly check ==="
M7_FLAGS=(
  -mcpu=cortex-m7
  -mthumb
  -mfpu=fpv5-d16
  -mfloat-abi=hard
  -O2
  -DBUILD_PROFILE_RELEASE
  -DSAFETY_CTRL_TARGET_STM32H7
)
for rev_d in 0 1; do
  m7_dir="${OUT_BASE}/m7_rel_revd_${rev_d}"
  mkdir -p "${m7_dir}"
  for src in "${ALL_PROD_SRCS[@]}"; do
    base="$(basename "${src}" .c)"
    arm-none-eabi-gcc "${STRICT_CFLAGS[@]}" "${M7_FLAGS[@]}" -DSAFETY_CTRL_BOARD_REV_D="${rev_d}" \
      -I"${ROOT_DIR}/include" -I"${ROOT_DIR}/src" \
      -c "${src}" -o "${m7_dir}/${base}.o"
  done
  echo "PASS: Cortex-M7 -O2 RELEASE (REV_D=${rev_d}) — 7/7 TUs clean"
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
echo "PASS (WP2-FR-01): Cortex-M7 -O2 disassembly confirms BSRR-only writes (zero GPIOD->ODR RMW)"

# Strip absolute ROOT_DIR prefix from generated .su text files so out_host/ contains zero absolute-path text hits
find "${OUT_BASE}" -name "*.su" -exec sed -i "s|${ROOT_DIR}/||g" {} +

echo ""
echo "=== [5/5] All host, coverage, negative-compile, clang-tidy, exhaustive cppcheck, and Cortex-M7 -O2 RELEASE gates passed ==="
