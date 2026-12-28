#!/usr/bin/env bash
set -euo pipefail

# KDI-1 WP7 Supervision gate (Phase B Final). Resolves paths via pwd -P; no absolute paths.
ROOT_DIR="$(cd -P -- "$(dirname -- "$0")/.." && pwd -P)"
if [[ -n "${KDI1_TOOLS:-}" ]]; then
  KDI1_TOOLS="$(cd -P -- "${KDI1_TOOLS}" && pwd -P)"
else
  KDI1_TOOLS="$(cd -P -- "${ROOT_DIR}/../tools" && pwd -P)"
fi
if [[ -n "${KDI1_CI:-}" ]]; then
  KDI1_CI="$(cd -P -- "${KDI1_CI}" && pwd -P)"
else
  KDI1_CI="$(cd -P -- "${ROOT_DIR}/../ci" && pwd -P)"
fi
if [[ -n "${KDI1_HEAVY_SH:-}" ]]; then
  HEAVY_SH="${KDI1_HEAVY_SH}"
else
  HEAVY_SH="${KDI1_TOOLS}/heavy.sh"
fi
OUT_BASE="${ROOT_DIR}/out_host"
ALLOWLIST="${ROOT_DIR}/scripts/cppcheck_allowlist.txt"
TEST_HOOK_DEFINES=(KDI1_SUPERVISION_TEST_HOOKS)

# Shared WP gate (Lead ask-54txai): sourced for EXIT cleanup trap.
CI_GATE="${KDI1_CI}/scripts/kdi1_wp_gate.sh"
[[ -f "${CI_GATE}" ]] || { echo "ERROR: shared gate kdi1_wp_gate.sh missing" >&2; exit 1; }
# shellcheck source=/dev/null
source "${CI_GATE}"
kdi1_gate_install_cleanup "${OUT_BASE}"

[[ -x "${HEAVY_SH}" ]] || { echo "ERROR: heavy.sh missing" >&2; exit 1; }
for t in gcc arm-none-eabi-gcc cppcheck clang-tidy gcovr gcov cmake ninja; do
  command -v "${t}" >/dev/null 2>&1 || { echo "ERROR: ${t} required" >&2; exit 1; }
done

rm -rf "${OUT_BASE}"
mkdir -p "${OUT_BASE}"

SRCS=(
  "src/svc_ram_sm3.c"
  "src/svc_watchdog.c"
  "src/svc_led.c"
  "src/svc_log.c"
  "src/svc_telemetry.c"
  "src/svc_monitor_task.c"
)
MOD_SRCS=(
  "${ROOT_DIR}/src/svc_ram_sm3.c"
  "${ROOT_DIR}/src/svc_watchdog.c"
  "${ROOT_DIR}/src/svc_led.c"
  "${ROOT_DIR}/src/svc_log.c"
  "${ROOT_DIR}/src/svc_telemetry.c"
  "${ROOT_DIR}/src/svc_monitor_task.c"
)

STUB_SRCS=(
  "contracts/stubs/vbat_telemetry_if_stub.c"
  "contracts/stubs/can_inv_if_stub.c"
  "contracts/stubs/eth_if_stub.c"
  "contracts/stubs/service_port_if_stub.c"
  "tests/stubs/host_wp1_wp2_stubs.c"
  "tests/unity/unity.c"
  "tests/test_supervision.c"
)

INC_FLAGS=(
  "-I${ROOT_DIR}/include"
  "-I${ROOT_DIR}/src"
  "-I${ROOT_DIR}/contracts/include"
  "-I${ROOT_DIR}/contracts/upstream"
  "-I${ROOT_DIR}/tests/stubs"
  "-I${ROOT_DIR}/tests/unity"
)

WARN_FLAGS=(
  -std=c11 -Wall -Wextra -Werror -Wpedantic
  -Wconversion -Wsign-conversion -Wshadow -Wstrict-prototypes
  -Wmissing-prototypes -Wundef -Wcast-qual -Wswitch-enum -Wdouble-promotion
)

REVS=(
  "revC:0:0"
  "revD:1:0"
  "revE:1:1"
)

echo "=== [1/6] Host Unity tests (ASan/UBSan + coverage build, all 3 revs) ==="
for rev_spec in "${REVS[@]}"; do
  IFS=":" read -r rev_name rev_d rev_e <<< "${rev_spec}"
  rev_out="${OUT_BASE}/${rev_name}"
  mkdir -p "${rev_out}"
  REV_DEFS=("-DBUILD_PROFILE_DEBUG=1" "-DKDI1_BOARD_REV_D=${rev_d}" "-DKDI1_BOARD_REV_E=${rev_e}")
  echo "--- Host build & test: ${rev_name} (REV_D=${rev_d}, REV_E=${rev_e}) ---"

  # Pass A: ASan + UBSan runtime check
  asan_objs=()
  for s in "${SRCS[@]}"; do
    o="${rev_out}/asan_$(basename "${s}" .c).o"
    gcc "${WARN_FLAGS[@]}" -O0 -g -fsanitize=address,undefined -fno-omit-frame-pointer \
      -DKDI1_SUPERVISION_TEST_HOOKS=1 "${REV_DEFS[@]}" \
      "${INC_FLAGS[@]}" -c "${ROOT_DIR}/${s}" -o "${o}"
    asan_objs+=("${o}")
  done
  for s in "${STUB_SRCS[@]}"; do
    o="${rev_out}/asan_$(basename "${s}" .c).o"
    gcc -std=c11 -Wall -Wextra -Werror -O0 -g -fsanitize=address,undefined -fno-omit-frame-pointer \
      -DKDI1_SUPERVISION_TEST_HOOKS=1 "${REV_DEFS[@]}" \
      "${INC_FLAGS[@]}" -c "${ROOT_DIR}/${s}" -o "${o}"
    asan_objs+=("${o}")
  done
  gcc -fsanitize=address,undefined "${asan_objs[@]}" -o "${rev_out}/test_supervision_asan"
  "${rev_out}/test_supervision_asan" >/dev/null

  # Pass B: Coverage + GCC -fcondition-coverage MCDC build (checked by shared gate)
  objs=()
  for s in "${SRCS[@]}"; do
    o="${rev_out}/$(basename "${s}" .c).o"
    gcc "${WARN_FLAGS[@]}" -O0 -g --coverage -fcondition-coverage \
      -DKDI1_SUPERVISION_TEST_HOOKS=1 "${REV_DEFS[@]}" \
      "${INC_FLAGS[@]}" -c "${ROOT_DIR}/${s}" -o "${o}"
    objs+=("${o}")
  done
  for s in "${STUB_SRCS[@]}"; do
    o="${rev_out}/$(basename "${s}" .c).o"
    gcc -std=c11 -Wall -Wextra -Werror -O0 -g \
      -DKDI1_SUPERVISION_TEST_HOOKS=1 "${REV_DEFS[@]}" \
      "${INC_FLAGS[@]}" -c "${ROOT_DIR}/${s}" -o "${o}"
    objs+=("${o}")
  done
  gcc --coverage "${objs[@]}" -o "${rev_out}/test_supervision"
  "${rev_out}/test_supervision"
done

echo "=== [2/6] clang-tidy (all 6 production TUs, 4 configs: host/target x REV_D=0/1) ==="
for rev_d in 0 1; do
  clang-tidy --warnings-as-errors="*" "${MOD_SRCS[@]}" -- \
    -std=c11 -DBUILD_PROFILE_DEBUG=1 "-DKDI1_BOARD_REV_D=${rev_d}" -DKDI1_BOARD_REV_E=0 "${INC_FLAGS[@]}"
  clang-tidy --warnings-as-errors="*" "${MOD_SRCS[@]}" -- \
    -std=c11 -DBUILD_PROFILE_RELEASE=1 -DSUPERVISION_TARGET_STM32H7=1 "-DKDI1_BOARD_REV_D=${rev_d}" -DKDI1_BOARD_REV_E=0 "${INC_FLAGS[@]}"
done

echo "=== [3/6] cppcheck --check-level=exhaustive + MISRA C:2012 (4 configs via heavy.sh) ==="
for rev_d in 0 1; do
  "${HEAVY_SH}" cppcheck --enable=all --check-level=exhaustive --std=c11 \
    --inline-suppr --suppress=missingIncludeSystem --suppress=unusedFunction \
    --suppress=unmatchedSuppression --suppress=checkersReport \
    "--suppress=*:${ROOT_DIR}/contracts/*" \
    --addon=misra --error-exitcode=0 \
    -DBUILD_PROFILE_DEBUG=1 "-DKDI1_BOARD_REV_D=${rev_d}" -DKDI1_BOARD_REV_E=0 \
    -I"${ROOT_DIR}/include" -I"${ROOT_DIR}/src" \
    -I"${ROOT_DIR}/contracts/include" -I"${ROOT_DIR}/contracts/upstream" \
    "${MOD_SRCS[@]}" > "${OUT_BASE}/cppcheck_host_d${rev_d}.txt" 2>&1
  "${HEAVY_SH}" cppcheck --enable=all --check-level=exhaustive --std=c11 \
    --inline-suppr --suppress=missingIncludeSystem --suppress=unusedFunction \
    --suppress=unmatchedSuppression --suppress=checkersReport \
    "--suppress=*:${ROOT_DIR}/contracts/*" \
    --addon=misra --error-exitcode=0 \
    -DBUILD_PROFILE_RELEASE=1 -DSUPERVISION_TARGET_STM32H7=1 -D__arm__=1 -D__ARM_ARCH=7 "-DKDI1_BOARD_REV_D=${rev_d}" -DKDI1_BOARD_REV_E=0 \
    -I"${ROOT_DIR}/include" -I"${ROOT_DIR}/src" \
    -I"${ROOT_DIR}/contracts/include" -I"${ROOT_DIR}/contracts/upstream" \
    "${MOD_SRCS[@]}" > "${OUT_BASE}/cppcheck_target_d${rev_d}.txt" 2>&1
done

echo "=== [4/6] Cortex-M7 -O2 RELEASE cross-compile (all 3 revs via heavy.sh) ==="
M7_FLAGS=(
  -mcpu=cortex-m7 -mthumb -mfpu=fpv5-d16 -mfloat-abi=hard
  -O2 -ffreestanding -fno-common -DSUPERVISION_TARGET_STM32H7=1
)
for rev_spec in "${REVS[@]}"; do
  IFS=":" read -r rev_name rev_d rev_e <<< "${rev_spec}"
  m7_out="${OUT_BASE}/m7_${rev_name}"
  mkdir -p "${m7_out}"
  echo "--- M7 build: ${rev_name} (REV_D=${rev_d}, REV_E=${rev_e}) ---"
  for s in "${SRCS[@]}"; do
    o="${m7_out}/$(basename "${s}" .c).o"
    "${HEAVY_SH}" arm-none-eabi-gcc "${WARN_FLAGS[@]}" "${M7_FLAGS[@]}" \
      -DBUILD_PROFILE_RELEASE=1 "-DKDI1_BOARD_REV_D=${rev_d}" "-DKDI1_BOARD_REV_E=${rev_e}" \
      "${INC_FLAGS[@]}" -c "${ROOT_DIR}/${s}" -o "${o}"
  done
done

echo "--- M7 ELF section & privilege-isolation proof (WP7-F-03 / WP7-F2-01) ---"
arm-none-eabi-objdump -h "${OUT_BASE}/m7_revD/svc_watchdog.o" | grep -q ' \.monitor_data ' \
  || { echo "FAIL: .monitor_data missing in m7_revD/svc_watchdog.o" >&2; exit 1; }
if arm-none-eabi-objdump -h "${OUT_BASE}/m7_revD/svc_watchdog.o" | grep -q 'kdi1_monitor_data'; then
  echo "FAIL: stale .kdi1_monitor_data section found in m7_revD/svc_watchdog.o" >&2; exit 1
fi
for fn in supervision_step supervision_get_spoof_count; do
  if arm-none-eabi-objdump -dr "${OUT_BASE}/m7_revD/svc_watchdog.o" \
    | awk -v f="<${fn}>:" '$0 ~ f {p=1; next} /^$/ {p=0} p {print}' \
    | grep -qE 'supervision_svc_read_priv_snapshot_handler|kdi1_supervision_priv'; then
    echo "FAIL: unprivileged ${fn} references privileged handler or .kdi1_supervision_priv on M7" >&2; exit 1
  fi
done
echo "PASS M7 objdump: .monitor_data present, .kdi1_monitor_data absent, 0 direct priv calls/relocs from supervision_step & supervision_get_spoof_count"

echo "=== [5/6] CMake + Ninja + ctest ==="
cmake -S "${ROOT_DIR}" -B "${OUT_BASE}/cmake" -G Ninja -DKDI1_BUILD_PROFILE=DEBUG >/dev/null
cmake --build "${OUT_BASE}/cmake" >/dev/null
ctest --test-dir "${OUT_BASE}/cmake" --output-on-failure

echo "=== [6/6] Shared WP gate (FR-12 strict, reverse DEV, coverage, sanitizer, release-hook, analysis-set, bounded-loop, sweep, cleanup) ==="
bash "${CI_GATE}" --wp supervision --root "${ROOT_DIR}" \
  --allowlist "${ALLOWLIST}" \
  --deviations "${ROOT_DIR}/docs/deviations.md" \
  --dev-prefix DEV-7 \
  --coverage-dir "${OUT_BASE}/revC" \
  --coverage-dir "${OUT_BASE}/revD" \
  --coverage-dir "${OUT_BASE}/revE" \
  --cppcheck-report "${OUT_BASE}/cppcheck_host_d0.txt" \
  --cppcheck-report "${OUT_BASE}/cppcheck_host_d1.txt" \
  --cppcheck-report "${OUT_BASE}/cppcheck_target_d0.txt" \
  --cppcheck-report "${OUT_BASE}/cppcheck_target_d1.txt" \
  || exit 1

echo "WP7 FULL GATE PASSED (all 3 revs)"
