#!/usr/bin/env bash
# KDI-1 WP4 CAN gate. Works from any cwd; exits non-zero on any failure.
set -euo pipefail

ROOT_DIR="$(cd -P -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd -P)"
KDI1_TOOLS="$(cd -P -- "${ROOT_DIR}/../tools" && pwd -P)"
# heavy.sh: sibling tools directory by default; KDI1_HEAVY_SH overrides it (WP4-05).
if [[ -n "${KDI1_HEAVY_SH:-}" ]]; then
  KDI1_TOOLS="$(cd -P -- "$(dirname -- "${KDI1_HEAVY_SH}")" && pwd -P)"
fi
OUT_BASE="${ROOT_DIR}/out_host"
# Shared WP gate (Lead ask-54txai): ../ci by default, KDI1_CI overrides.
if [[ -n "${KDI1_CI:-}" ]]; then
  KDI1_CI="$(cd -P -- "${KDI1_CI}" && pwd -P)"
else
  KDI1_CI="$(cd -P -- "${ROOT_DIR}/../ci" && pwd -P)"
fi
CI_GATE="${KDI1_CI}/scripts/kdi1_wp_gate.sh"
[[ -f "${CI_GATE}" ]] || { echo "ERROR: shared gate kdi1_wp_gate.sh missing" >&2; exit 1; }
# shellcheck source=/dev/null
source "${CI_GATE}"
kdi1_gate_install_cleanup "${OUT_BASE}"
ALLOWLIST="${ROOT_DIR}/scripts/cppcheck_allowlist.txt"

rm -rf "${OUT_BASE}"
mkdir -p "${OUT_BASE}"

for tool in gcc arm-none-eabi-gcc arm-none-eabi-objdump cppcheck clang-tidy gcovr gcov cmake ninja rg flock; do
  if ! command -v "${tool}" >/dev/null 2>&1; then
    echo "ERROR: required tool missing: ${tool}" >&2
    exit 1
  fi
done

STRICT_CFLAGS=(
  -std=c11 -Wall -Wextra -Werror -pedantic
  -Wconversion -Wsign-conversion -Wshadow
  -Wstrict-prototypes -Wmissing-prototypes -Wundef
  -Wcast-qual -Wcast-align -Wdouble-promotion -Wformat=2
  -fno-common -fstack-usage
)

INC=(
  -I"${ROOT_DIR}/include"
  -I"${ROOT_DIR}/contracts/include"
  -I"${ROOT_DIR}/contracts/wp1"
  -I"${ROOT_DIR}/contracts/wp2"
  -I"${ROOT_DIR}/src"
  -I"${ROOT_DIR}/src/stubs"
)

# Covered modules (host-testable).
COVERED_SRCS=(
  "${ROOT_DIR}/src/can_inv_bit_timing.c"
  "${ROOT_DIR}/src/can_inv_codec.c"
  "${ROOT_DIR}/src/can_inv_bus_silent.c"
  "${ROOT_DIR}/src/drv_fdcan.c"
  "${ROOT_DIR}/src/can_inv_core.c"
  "${ROOT_DIR}/src/inverter_if_impl.c"
)
# Task loop: compiled everywhere, not host-testable (infinite loop).
TASK_SRCS=( "${ROOT_DIR}/src/can_inv_task.c" )
HOST_HW_SRCS=( "${ROOT_DIR}/src/stubs/fdcan_hw_host.c" )
TARGET_HW_SRCS=( "${ROOT_DIR}/src/fdcan_hw_stm32.c" )
PROD_SRCS=( "${COVERED_SRCS[@]}" "${TASK_SRCS[@]}" "${HOST_HW_SRCS[@]}" "${TARGET_HW_SRCS[@]}" )
TARGET_SRCS=( "${COVERED_SRCS[@]}" "${TASK_SRCS[@]}" "${TARGET_HW_SRCS[@]}" )

# Contract copies must be unchanged since they were copied.
echo "=== [0] Contract copy integrity ==="
( cd "${ROOT_DIR}" && grep -E '^[0-9a-f]{64}  ' contracts/CONTRACTS_VERSION | sha256sum -c --quiet )
echo "PASS: contract copies match CONTRACTS_VERSION"

run_variant() {
  local rev_d="$1"
  local bd="${OUT_BASE}/revd_${rev_d}"
  mkdir -p "${bd}"
  echo ""
  echo "=== [1] Host build, Unity tests, line/branch/MCDC coverage (KDI1_BOARD_REV_D=${rev_d}) ==="
  local objs=()
  for src in "${COVERED_SRCS[@]}"; do
    local base
    base="$(basename "${src}" .c)"
    gcc "${STRICT_CFLAGS[@]}" -O0 -g -fprofile-arcs -ftest-coverage -fcondition-coverage \
      -DBUILD_PROFILE_DEBUG -DCAN_INV_HOST_TEST -DKDI1_BOARD_REV_D="${rev_d}" "${INC[@]}" -c "${src}" -o "${bd}/${base}.o"
    objs+=("${bd}/${base}.o")
  done
  gcc "${STRICT_CFLAGS[@]}" -O0 -g -DBUILD_PROFILE_DEBUG -DCAN_INV_HOST_TEST -DKDI1_BOARD_REV_D="${rev_d}" "${INC[@]}" \
    -c "${ROOT_DIR}/src/can_inv_task.c" -o "${bd}/can_inv_task.o"
  gcc "${STRICT_CFLAGS[@]}" -O0 -g -DBUILD_PROFILE_DEBUG -DCAN_INV_HOST_TEST -DKDI1_BOARD_REV_D="${rev_d}" "${INC[@]}" \
    -c "${ROOT_DIR}/src/stubs/wp4_host_stubs.c" -o "${bd}/wp4_host_stubs.o"
  gcc "${STRICT_CFLAGS[@]}" -O0 -g -DBUILD_PROFILE_DEBUG -DCAN_INV_HOST_TEST -DKDI1_BOARD_REV_D="${rev_d}" "${INC[@]}"     -c "${ROOT_DIR}/src/stubs/fdcan_hw_host.c" -o "${bd}/fdcan_hw_host.o"
  gcc -std=c11 -O0 -g -Wall -Wextra -Werror -I"${ROOT_DIR}/tests/unity" \
    -c "${ROOT_DIR}/tests/unity/unity.c" -o "${bd}/unity.o"
  gcc "${STRICT_CFLAGS[@]}" -O0 -g -DBUILD_PROFILE_DEBUG -DCAN_INV_HOST_TEST -DKDI1_BOARD_REV_D="${rev_d}" "${INC[@]}" \
    -I"${ROOT_DIR}/tests/unity" -c "${ROOT_DIR}/tests/test_can_inv_phase_a.c" -o "${bd}/test.o"
  gcc -fprofile-arcs -ftest-coverage "${objs[@]}" "${bd}/can_inv_task.o" "${bd}/wp4_host_stubs.o" "${bd}/fdcan_hw_host.o" \
    "${bd}/unity.o" "${bd}/test.o" -o "${bd}/test_can_inv"
  "${bd}/test_can_inv"

  echo "--- gcovr line & branch coverage (REV_D=${rev_d}) ---"
  ( cd "${ROOT_DIR}" && gcovr --root "${ROOT_DIR}" --object-directory "${bd}" "${bd}" \
      --filter "${ROOT_DIR}/src/" --exclude "${ROOT_DIR}/src/stubs/" \
      --exclude "${ROOT_DIR}/src/can_inv_task.c" \
      --txt-metric branch --print-summary --fail-under-line 100 --fail-under-branch 100 )

  echo "--- gcov -b -g MCDC coverage per module (REV_D=${rev_d}) ---"
  (
    cd "${bd}"
    mcdc_fail=0
    for src in "${COVERED_SRCS[@]}"; do
      base="$(basename "${src}" .c)"
      out="$(gcov -b -g "${base}.o")"
      echo "${out}" | grep -E "File '|Lines executed:|Branches executed:|Condition outcomes covered:"
      while IFS= read -r cl; do
        if [[ "${cl}" =~ Condition\ outcomes\ covered:([0-9.]+)%\ of\ ([0-9]+) ]]; then
          if [[ "${BASH_REMATCH[1]}" != "100.00" ]]; then
            echo "FAIL: MCDC below 100% in ${base}.c (${BASH_REMATCH[1]}%)" >&2
            mcdc_fail=1
          fi
        fi
      done <<< "${out}"
    done
    rm -f ./*.gcov
    if [[ "${mcdc_fail}" -ne 0 ]]; then
      exit 1
    fi
  )

  echo "--- clang-tidy cert-*, bugprone-* with --header-filter (REV_D=${rev_d}) ---"
  clang-tidy --quiet \
    --checks='-*,cert-*,bugprone-*,-bugprone-easily-swappable-parameters' \
    --header-filter="^${ROOT_DIR}/(include|src)/.*" \
    --warnings-as-errors='*' \
    "${PROD_SRCS[@]}" \
    -- -std=c11 -DBUILD_PROFILE_DEBUG -DCAN_INV_HOST_TEST -DKDI1_BOARD_REV_D="${rev_d}" "${INC[@]}"

  echo "--- cppcheck --check-level=exhaustive --addon=misra (REV_D=${rev_d}), via heavy lock ---"
  "${KDI1_TOOLS}/heavy.sh" cppcheck --enable=all --std=c11 --check-level=exhaustive \
    --inline-suppr --suppress=missingIncludeSystem --suppress=unusedFunction \
    --addon=/usr/lib/x86_64-linux-gnu/cppcheck/addons/misra.py \
    --template='{file}:{line}:{column}: {severity}: {message} [{id}]' \
    -DBUILD_PROFILE_DEBUG -DCAN_INV_HOST_TEST -DKDI1_BOARD_REV_D="${rev_d}" "${INC[@]}" "${PROD_SRCS[@]}" \
    > "${OUT_BASE}/cppcheck_revd_${rev_d}.txt" 2>&1
  echo "cppcheck report written (REV_D=${rev_d}); evaluated by the shared gate"
}

run_variant 0
run_variant 1

# Target configuration analysis (Lead ask-efbljo, WP4-L-03): cppcheck/MISRA and
# clang-tidy with -DCAN_INV_TARGET_STM32H7, REV_D 0 and 1. Host stubs are not
# target translation units; src/fdcan_hw_stm32.c is.
for rev_d in 0 1; do
  echo "--- target clang-tidy (REV_D=${rev_d}) ---"
  clang-tidy --quiet     --checks='-*,cert-*,bugprone-*,-bugprone-easily-swappable-parameters'     --header-filter="^${ROOT_DIR}/(include|src)/.*"     --warnings-as-errors='*'     "${TARGET_SRCS[@]}"     -- -std=c11 -DBUILD_PROFILE_RELEASE -DCAN_INV_TARGET_STM32H7 -DKDI1_BOARD_REV_D="${rev_d}" "${INC[@]}"
  echo "--- target cppcheck --addon=misra (REV_D=${rev_d}) ---"
  "${KDI1_TOOLS}/heavy.sh" cppcheck --enable=all --std=c11 --check-level=exhaustive     --inline-suppr --suppress=missingIncludeSystem --suppress=unusedFunction     --addon=/usr/lib/x86_64-linux-gnu/cppcheck/addons/misra.py     --template='{file}:{line}:{column}: {severity}: {message} [{id}]'     -DBUILD_PROFILE_RELEASE -DCAN_INV_TARGET_STM32H7 -DKDI1_BOARD_REV_D="${rev_d}" "${INC[@]}" "${TARGET_SRCS[@]}"     > "${OUT_BASE}/cppcheck_target_revd_${rev_d}.txt" 2>&1
  echo "target cppcheck report written (REV_D=${rev_d})"
done

echo ""
echo "=== [2] Host -O2 -DBUILD_PROFILE_RELEASE compile ==="
for rev_d in 0 1; do
  rd="${OUT_BASE}/host_rel_revd_${rev_d}"
  mkdir -p "${rd}"
  for src in "${PROD_SRCS[@]}"; do
    gcc "${STRICT_CFLAGS[@]}" -O2 -DBUILD_PROFILE_RELEASE -DKDI1_BOARD_REV_D="${rev_d}" "${INC[@]}" \
      -c "${src}" -o "${rd}/$(basename "${src}" .c).o"
  done
  echo "PASS: host -O2 RELEASE (REV_D=${rev_d})"
done

echo ""
echo "=== [3] Cortex-M7 -O2 -DBUILD_PROFILE_RELEASE compile (heavy lock) ==="
M7=( -mcpu=cortex-m7 -mthumb -mfpu=fpv5-d16 -mfloat-abi=hard -O2 -DBUILD_PROFILE_RELEASE )
for rev_d in 0 1; do
  md="${OUT_BASE}/m7_rel_revd_${rev_d}"
  mkdir -p "${md}"
  for src in "${TARGET_SRCS[@]}"; do
    "${KDI1_TOOLS}/heavy.sh" arm-none-eabi-gcc "${STRICT_CFLAGS[@]}" "${M7[@]}" \
      -DCAN_INV_TARGET_STM32H7 -DKDI1_BOARD_REV_D="${rev_d}" "${INC[@]}" \
      -c "${src}" -o "${md}/$(basename "${src}" .c).o"
  done
  echo "PASS: Cortex-M7 -O2 RELEASE (REV_D=${rev_d})"
done

echo ""
LOG_DIR="$(mktemp -d)"
# Keep the shared out_host cleanup and also remove the CMake log directory.
trap 'rm -rf "${LOG_DIR}"; rm -rf -- "${OUT_BASE}"' EXIT

echo ""
echo "=== [3b] Negative compile: CAN_INV_HOST_TEST must #error in RELEASE ==="
neg="${OUT_BASE}/neg_release_hooks"
mkdir -p "${neg}"
for src in src/can_inv_core.c src/drv_fdcan.c src/stubs/fdcan_hw_host.c src/stubs/wp4_host_stubs.c tests/test_can_inv_phase_a.c; do
  set +e
  gcc "${STRICT_CFLAGS[@]}" -O2 -DBUILD_PROFILE_RELEASE -DCAN_INV_HOST_TEST -DKDI1_BOARD_REV_D=0 "${INC[@]}" \
    -c "${ROOT_DIR}/${src}" -o "${neg}/$(basename "${src}" .c).o" > "${neg}/$(basename "${src}").log" 2>&1
  rc=$?
  set -e
  if [[ ${rc} -eq 0 ]]; then
    echo "FAIL: ${src} compiled with -DBUILD_PROFILE_RELEASE -DCAN_INV_HOST_TEST (exit 0); #error guard missing"
    exit 1
  fi
  if ! rg -q 'CAN_INV_HOST_TEST hooks must not be compiled in a RELEASE build' "${neg}/$(basename "${src}").log"; then
    echo "FAIL: ${src} failed to compile, but not because of the RELEASE hook #error"
    cat "${neg}/$(basename "${src}").log"
    exit 1
  fi
  echo "PASS: ${src} rejects -DBUILD_PROFILE_RELEASE -DCAN_INV_HOST_TEST (exit ${rc})"
done

echo ""
echo "=== [3c] nm: no DEV-411 hook symbol in M7 RELEASE objects ==="
hook_re='can_inv_test_|drv_fdcan_test_|fdcan_host_'
for rev_d in 0 1; do
  md="${OUT_BASE}/m7_rel_revd_${rev_d}"
  hits=$(arm-none-eabi-nm "${md}"/*.o | rg "${hook_re}" || true)
  if [[ -n "${hits}" ]]; then
    echo "FAIL: DEV-411 hook symbol in M7 RELEASE objects (REV_D=${rev_d})"
    echo "${hits}"
    exit 1
  fi
  echo "PASS: no DEV-411 hook symbol in M7 RELEASE objects (REV_D=${rev_d})"
done

echo "=== [4] CMake + Ninja: host tests and Cortex-M7 RELEASE objects ==="
"${KDI1_TOOLS}/heavy.sh" cmake -S "${ROOT_DIR}" -B "${OUT_BASE}/cmake_host" -G Ninja \
  -DCMAKE_BUILD_TYPE=Debug -DKDI1_BOARD_REV_D=0 > "${LOG_DIR}/cmake_host.log"
cmake --build "${OUT_BASE}/cmake_host" >> "${LOG_DIR}/cmake_host.log"
ctest --test-dir "${OUT_BASE}/cmake_host" --output-on-failure >> "${LOG_DIR}/cmake_host.log"
echo "PASS: CMake host build and tests"
"${KDI1_TOOLS}/heavy.sh" cmake -S "${ROOT_DIR}" -B "${OUT_BASE}/cmake_m7" -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE="${ROOT_DIR}/cmake/arm-none-eabi.cmake" -DCMAKE_BUILD_TYPE=Release \
  > "${LOG_DIR}/cmake_m7.log"
"${KDI1_TOOLS}/heavy.sh" cmake --build "${OUT_BASE}/cmake_m7" >> "${LOG_DIR}/cmake_m7.log"
echo "PASS: CMake Cortex-M7 RELEASE build"

echo ""
# Generated build trees stay until exit so the shared gate can read coverage and
# cppcheck reports; the EXIT trap installed by kdi1_gate_install_cleanup removes them.

echo "=== [5] Shared WP gate (FR-12 strict, reverse DEV check, coverage, naming sweep, cleanup) ==="
bash "${CI_GATE}" --wp can_inv --root "${ROOT_DIR}" \
  --allowlist "${ALLOWLIST}" \
  --deviations "${ROOT_DIR}/docs/deviations.md" \
  --dev-prefix DEV-4 \
  --coverage-dir "${OUT_BASE}/revd_0" \
  --coverage-dir "${OUT_BASE}/revd_1" \
  --cppcheck-report "${OUT_BASE}/cppcheck_revd_0.txt" --cppcheck-report "${OUT_BASE}/cppcheck_revd_1.txt" --cppcheck-report "${OUT_BASE}/cppcheck_target_revd_0.txt" --cppcheck-report "${OUT_BASE}/cppcheck_target_revd_1.txt" \
  || exit 1

echo ""
echo "=== [6] All WP4 gates passed ==="
