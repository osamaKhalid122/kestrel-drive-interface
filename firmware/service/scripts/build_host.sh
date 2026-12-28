#!/usr/bin/env bash
set -euo pipefail

# KDI-1 WP6 Service Port gate. Resolves its root physically; no absolute paths.
ROOT_DIR="$(cd -P -- "$(dirname -- "$0")/.." && pwd -P)"
KDI1_TOOLS="$(cd -P -- "${ROOT_DIR}/../tools" 2>/dev/null && pwd -P || true)"
HEAVY_SH="${KDI1_HEAVY_SH:-${KDI1_TOOLS}/heavy.sh}"
OUT_BASE="${ROOT_DIR}/out_host"

# Shared WP gate (Lead ask-54txai): sourced for the cleanup helper.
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

if [[ ! -x "${HEAVY_SH}" ]]; then
  echo "ERROR: shared heavy-job wrapper missing (set KDI1_HEAVY_SH or provide ../tools/heavy.sh)" >&2
  exit 1
fi
for tool in gcc arm-none-eabi-gcc cppcheck clang-tidy gcovr gcov cmake ninja rg; do
  if ! command -v "${tool}" >/dev/null 2>&1; then
    echo "ERROR: required tool missing: ${tool}" >&2
    exit 1
  fi
done

rm -rf "${OUT_BASE}"
mkdir -p "${OUT_BASE}"

STRICT_CFLAGS=(
  -std=c11 -Wall -Wextra -Werror -pedantic
  -Wconversion -Wsign-conversion -Wshadow
  -Wstrict-prototypes -Wmissing-prototypes -Wundef
  -Wcast-qual -Wcast-align -Wdouble-promotion -Wformat=2
  -fno-common -fstack-usage
)

INC=(
  -I"${ROOT_DIR}/include"
  -I"${ROOT_DIR}/src"
  -I"${ROOT_DIR}/contracts/include"
  -I"${ROOT_DIR}/contracts/stubs"
  -I"${ROOT_DIR}/contracts/frozen"
  -I"${ROOT_DIR}/tests"
)

WP6_SRCS=(
  "${ROOT_DIR}/src/service_port.c"
  "${ROOT_DIR}/src/service_cmds.c"
  "${ROOT_DIR}/src/drv_usb_cdc.c"
  "${ROOT_DIR}/src/drv_uart.c"
  "${ROOT_DIR}/src/service_task.c"
  "${ROOT_DIR}/src/service_sha256.c"
)

# Consumed contract stubs (host tests only). service_port_if_stub.c is NOT linked:
# WP6 implements service_port_if.h itself.
STUB_SRCS=(
  "${ROOT_DIR}/contracts/stubs/osal_stub.c"
  "${ROOT_DIR}/contracts/stubs/supervision_if_stub.c"
  "${ROOT_DIR}/contracts/stubs/telemetry_if_stub.c"
  "${ROOT_DIR}/contracts/stubs/can_inv_if_stub.c"
  "${ROOT_DIR}/contracts/stubs/eth_if_stub.c"
  "${ROOT_DIR}/contracts/stubs/vbat_telemetry_if_stub.c"
  "${ROOT_DIR}/tests/safety_ctrl_stub.c"
)

PUBLIC_HEADERS=(
  service_port_if.h drv_usb_cdc.h drv_uart.h service_task.h service_cmds.h
)

echo "=== [1/7] Public header compile checks ==="
for hdr in "${PUBLIC_HEADERS[@]}"; do
  one="${OUT_BASE}/hdr_${hdr%.h}.c"
  printf '#include "%s"\nint hdr_chk(void);\nint hdr_chk(void) { return 0; }\n' "${hdr}" > "${one}"
  gcc "${STRICT_CFLAGS[@]}" -O0 -DBUILD_PROFILE_RELEASE "${INC[@]}" -c "${one}" -o "${OUT_BASE}/hdr_${hdr%.h}.o"
done
all="${OUT_BASE}/hdr_all.c"
: > "${all}"
for hdr in "${PUBLIC_HEADERS[@]}"; do printf '#include "%s"\n' "${hdr}" >> "${all}"; done
printf 'int hdr_chk_all(void);\nint hdr_chk_all(void) { return 0; }\n' >> "${all}"
gcc "${STRICT_CFLAGS[@]}" -O0 -DBUILD_PROFILE_RELEASE "${INC[@]}" -c "${all}" -o "${OUT_BASE}/hdr_all.o"
echo "PASS: ${#PUBLIC_HEADERS[@]} public headers compile clean standalone and combined"

# WP2-FR-12: fixed-string allowlist keyed to (file, rule, line)
check_cppcheck_allowlist() {
  local rev_d="$1"
  local raw_out="$2"
  local undocumented=0
  local documented=0
  while IFS= read -r line; do
    [[ -z "${line}" ]] && continue
    local rel="${line#${ROOT_DIR}/}"
    local re='^([^:]+):([0-9]+):[0-9]+: (error|warning|style|performance|portability): .*\[([^]]+)\]$'
    if [[ "${rel}" =~ ${re} ]]; then
      local fpath="${BASH_REMATCH[1]}"
      local fline="${BASH_REMATCH[2]}"
      local sev="${BASH_REMATCH[3]}"
      local cid="${BASH_REMATCH[4]}"
      if [[ "${sev}" == "error" || "${sev}" == "warning" ]]; then
        echo "FAIL (cppcheck ${sev}): ${rel}" >&2
        undocumented=$((undocumented + 1))
      else
        local matched=0
        while IFS='|' read -r dev_id a_file a_rule a_loc; do
          [[ -z "${dev_id}" || "${dev_id}" == "#"* ]] && continue
          a_file="$(echo "${a_file}" | xargs)"
          a_rule="$(echo "${a_rule}" | xargs)"
          a_loc="$(echo "${a_loc}" | xargs)"
          if [[ "${a_file}" == "${fpath}" && "${a_rule}" == "${cid}" && "${a_loc}" == "${fline}" ]]; then
            matched=1
            break
          fi
        done < "${ALLOWLIST}"
        if [[ "${matched}" -eq 1 ]]; then
          documented=$((documented + 1))
        else
          echo "FAIL (undocumented cppcheck finding): ${rel}" >&2
          undocumented=$((undocumented + 1))
        fi
      fi
    fi
  done <<< "${raw_out}"
  echo "cppcheck summary (REV_D=${rev_d}): ${documented} documented, ${undocumented} undocumented/error"
  if [[ "${undocumented}" -ne 0 ]]; then
    exit 1
  fi
}

run_rev_d_variant() {
  local rev_d="$1"
  local build_dir="${OUT_BASE}/revd_${rev_d}"
  mkdir -p "${build_dir}"
  echo ""
  echo "=== [2/7] Host Unity tests + line/branch/MCDC coverage (KDI1_BOARD_REV_D=${rev_d}) ==="
  local objs=()
  local src base
  for src in "${WP6_SRCS[@]}"; do
    base="$(basename "${src}" .c)"
    gcc "${STRICT_CFLAGS[@]}" -O0 -g -fprofile-arcs -ftest-coverage -fcondition-coverage \
      -DBUILD_PROFILE_DEBUG -DKDI1_BOARD_REV_D="${rev_d}" \
      -DSERVICE_TEST_HOOKS -DSERVICE_HOST_BOUNDED_LOOP \
      "${INC[@]}" -c "${src}" -o "${build_dir}/${base}.o"
    objs+=("${build_dir}/${base}.o")
  done
  for src in "${STUB_SRCS[@]}"; do
    base="stub_$(basename "${src}" .c)"
    gcc -std=c11 -O0 -g -Wall -Wextra -Werror -DBUILD_PROFILE_DEBUG "${INC[@]}" -c "${src}" -o "${build_dir}/${base}.o"
    objs+=("${build_dir}/${base}.o")
  done
  gcc -std=c11 -O0 -g -I"${ROOT_DIR}/tests/unity" -c "${ROOT_DIR}/tests/unity/unity.c" -o "${build_dir}/unity.o"
  gcc -std=c11 -O0 -g -Wall -Wextra -Werror -DBUILD_PROFILE_DEBUG -DSERVICE_TEST_HOOKS \
    "${INC[@]}" -I"${ROOT_DIR}/tests/unity" \
    -c "${ROOT_DIR}/tests/test_service_phase_a.c" -o "${build_dir}/test_service_phase_a.o"
  gcc -std=c11 -O0 -g -Wall -Wextra -Werror -DBUILD_PROFILE_DEBUG -DSERVICE_TEST_HOOKS "${INC[@]}" -I"${ROOT_DIR}/tests/unity" -c "${ROOT_DIR}/tests/test_service_phase_b.c" -o "${build_dir}/test_service_phase_b.o"
  gcc -fprofile-arcs -ftest-coverage "${objs[@]}" "${build_dir}/unity.o" "${build_dir}/test_service_phase_a.o" "${build_dir}/test_service_phase_b.o" \
    -o "${build_dir}/test_service_phase_a"
  "${build_dir}/test_service_phase_a"

  echo "--- deterministic framer/parser fuzz (WP6-04, REV_D=${rev_d}) ---"
  gcc -std=c11 -O1 -g -Wall -Wextra -Werror -Wconversion -Wsign-conversion -DBUILD_PROFILE_DEBUG -DSERVICE_TEST_HOOKS     "${INC[@]}" "${ROOT_DIR}/tests/fuzz_service.c" "${ROOT_DIR}"/src/*.c "${STUB_SRCS[@]}" -o "${build_dir}/fuzz_service"
  "${build_dir}/fuzz_service"

  echo "--- gcovr line & branch coverage (REV_D=${rev_d}) ---"
  ( cd "${ROOT_DIR}" && gcovr --root "${ROOT_DIR}" --object-directory "${build_dir}" "${build_dir}" \
      --filter "${ROOT_DIR}/src/" --txt-metric branch --print-summary \
      --fail-under-line 100 --fail-under-branch 100 )

  echo "--- gcov -b -g MCDC per module (REV_D=${rev_d}) ---"
  ( cd "${build_dir}"
    for src in "${WP6_SRCS[@]}"; do
      base="$(basename "${src}" .c)"
      gcov -b -g "${base}.o" | grep -E "File '|Lines executed:|Branches executed:|Condition outcomes covered:|No conditions" || true
    done
    for f in ./*.gcov; do
      [[ -e "${f}" ]] || continue
      if grep -qE '^[[:space:]]*[0-9]+\*?%:.*(not covered|not executed)' "${f}"; then
        echo "MCDC not fully covered in ${f}:"
        grep -nE '^[[:space:]]*[0-9]+\*?%:.*(not covered|not executed)' "${f}"
      fi
    done
    rm -f ./*.gcov )

  echo "--- clang-tidy cert-*, bugprone-* with --header-filter (REV_D=${rev_d}) ---"
  clang-tidy --checks='-*,cert-*,bugprone-*,-bugprone-easily-swappable-parameters' \
    --header-filter="^${ROOT_DIR}/(include|src)/.*" --warnings-as-errors='*' \
    "${WP6_SRCS[@]}" -- -std=c11 -DBUILD_PROFILE_DEBUG -DKDI1_BOARD_REV_D="${rev_d}" \
    -DSERVICE_TEST_HOOKS "${INC[@]}"

  echo "--- cppcheck exhaustive + misra via heavy.sh (REV_D=${rev_d}) ---"
  local cpp_out
  cpp_out="$("${HEAVY_SH}" cppcheck --enable=all --std=c11 --check-level=exhaustive \
    --inline-suppr --suppress=missingIncludeSystem \
    --addon=/usr/lib/x86_64-linux-gnu/cppcheck/addons/misra.py \
    -DBUILD_PROFILE_DEBUG -DKDI1_BOARD_REV_D="${rev_d}" -DSERVICE_TEST_HOOKS \
    "${INC[@]}" "${WP6_SRCS[@]}" 2>&1)"
  printf '%s\n' "${cpp_out}" > "${OUT_BASE}/cppcheck_revd_${rev_d}.txt"
  check_cppcheck_allowlist "${rev_d}" "${cpp_out}"

  # Lead ask-efbljo: analyse every production TU in the target config too (SERVICE_TARGET_STM32H7, RELEASE).
  echo "--- clang-tidy cert-*, bugprone-* target SERVICE_TARGET_STM32H7 (REV_D=${rev_d}) ---"
  clang-tidy --checks='-*,cert-*,bugprone-*,-bugprone-easily-swappable-parameters'     --header-filter="^${ROOT_DIR}/(include|src)/.*" --warnings-as-errors='*'     "${WP6_SRCS[@]}" -- -std=c11 -DBUILD_PROFILE_RELEASE -DSERVICE_TARGET_STM32H7=1 -DKDI1_BOARD_REV_D="${rev_d}"     "${INC[@]}"

  echo "--- cppcheck exhaustive + misra target SERVICE_TARGET_STM32H7 (REV_D=${rev_d}) ---"
  cpp_out="$("${HEAVY_SH}" cppcheck --enable=all --std=c11 --check-level=exhaustive     --inline-suppr --suppress=missingIncludeSystem     --addon=/usr/lib/x86_64-linux-gnu/cppcheck/addons/misra.py     -DBUILD_PROFILE_RELEASE -DSERVICE_TARGET_STM32H7=1 -DKDI1_BOARD_REV_D="${rev_d}"     "${INC[@]}" "${WP6_SRCS[@]}" 2>&1)"
  printf '%s
' "${cpp_out}" > "${OUT_BASE}/cppcheck_target_revd_${rev_d}.txt"
  check_cppcheck_allowlist "${rev_d}" "${cpp_out}"
}

run_rev_d_variant 0
run_rev_d_variant 1

echo ""
echo "=== [3/7] Cortex-M7 -O2 -DBUILD_PROFILE_RELEASE compile via heavy.sh ==="
for rev_d in 0 1; do
  m7="${OUT_BASE}/m7_rel_revd_${rev_d}"
  mkdir -p "${m7}"
  for src in "${WP6_SRCS[@]}"; do
    base="$(basename "${src}" .c)"
    "${HEAVY_SH}" arm-none-eabi-gcc "${STRICT_CFLAGS[@]}" -mcpu=cortex-m7 -mthumb -mfpu=fpv5-d16 \
      -mfloat-abi=hard -O2 -ffunction-sections -fdata-sections \
      -DBUILD_PROFILE_RELEASE -DSERVICE_TARGET_STM32H7=1 -DKDI1_BOARD_REV_D="${rev_d}" \
      "${INC[@]}" -c "${src}" -o "${m7}/${base}.o"
  done
  echo "PASS: Cortex-M7 -O2 RELEASE compile (REV_D=${rev_d}) clean, ${#WP6_SRCS[@]} TUs"
done
arm-none-eabi-objdump -h "${OUT_BASE}/m7_rel_revd_0/drv_usb_cdc.o" | grep -E 'usb_cdc_buf' \
  && echo "PASS: USB CDC rings placed in .usb_cdc_buf (SRAM4 via WP1 linker)"
# Lead ruling 5: .usb_cdc_buf must be a power-of-two size, aligned to its size.
sec_line="$(arm-none-eabi-objdump -h "${OUT_BASE}/m7_rel_revd_0/drv_usb_cdc.o" | grep -E '^[[:space:]]*[0-9]+[[:space:]]+\.usb_cdc_buf[[:space:]]')"
sec_size=$((16#$(echo "${sec_line}" | awk '{print $3}')))
sec_align="$(echo "${sec_line}" | sed -E 's/.*2\*\*([0-9]+).*/\1/')"
if [[ "${sec_size}" -eq 2048 && "${sec_align}" -eq 11 ]]; then
  echo "PASS: .usb_cdc_buf size ${sec_size} bytes, alignment 2**${sec_align} (power of two, MPU-region compatible)"
else
  echo "FAIL: .usb_cdc_buf size ${sec_size} align 2**${sec_align}" >&2
  exit 1
fi

echo ""
echo "=== Test-hook RELEASE guards (Lead macro standard) ==="
TEST_HOOK_DEFINES=(KDI1_TEST_HOOKS SERVICE_TEST_HOOKS SERVICE_HOST_BOUNDED_LOOP)
HOOK_HEADERS=(include/drv_uart.h include/drv_usb_cdc.h include/service_task.h src/service_internal.h)
for hook in "${TEST_HOOK_DEFINES[@]}"; do
  for hdr in "${HOOK_HEADERS[@]}"; do
    neg="${OUT_BASE}/neg_hook.c"
    printf '#include "%s/%s"\nint neg_hook_tu(void);\nint neg_hook_tu(void) { return 0; }\n' "${ROOT_DIR}" "${hdr}" > "${neg}"
    if gcc -std=c11 -DBUILD_PROFILE_RELEASE "-D${hook}" "${INC[@]}" -c "${neg}" -o "${OUT_BASE}/neg_hook.o" 2> "${OUT_BASE}/neg_hook.log"; then
      echo "FAIL: RELEASE compile of ${hdr} with -D${hook} unexpectedly succeeded" >&2
      exit 1
    fi
    if ! grep -q "#error" "${OUT_BASE}/neg_hook.log"; then
      echo "FAIL: RELEASE compile of ${hdr} with -D${hook} failed without the #error guard" >&2
      cat "${OUT_BASE}/neg_hook.log" >&2
      exit 1
    fi
  done
  echo "PASS: negative compile BUILD_PROFILE_RELEASE + ${hook} fails with #error in all ${#HOOK_HEADERS[@]} hook headers"
done
# Lead extension: every WP6-owned host-stub / test TU and every hook TU must fail on
# its OWN guard. WP6 header includes are stripped from a temporary copy of the TU so
# the header guards cannot mask a missing TU guard.
NEG_TUS=(
  src/drv_uart.c src/drv_usb_cdc.c src/service_port.c src/service_task.c
  tests/safety_ctrl_stub.c tests/fuzz_service.c tests/test_service_phase_a.c tests/test_service_phase_b.c
)
for hook in "${TEST_HOOK_DEFINES[@]}"; do
  for tu in "${NEG_TUS[@]}"; do
    neg="${OUT_BASE}/neg_tu.c"
    sed -E '/^#include "(drv_uart|drv_usb_cdc|service_task|service_cmds|service_internal|service_hooks_cfg)\.h"/d' "${ROOT_DIR}/${tu}" > "${neg}"
    if gcc -std=c11 -DBUILD_PROFILE_RELEASE "-D${hook}" "${INC[@]}" -I"${ROOT_DIR}/tests/unity" -c "${neg}" -o "${OUT_BASE}/neg_tu.o" 2> "${OUT_BASE}/neg_tu.log"; then
      echo "FAIL: RELEASE compile of ${tu} with -D${hook} unexpectedly succeeded (own guard missing)" >&2
      exit 1
    fi
    if ! grep -q "#error" "${OUT_BASE}/neg_tu.log"; then
      echo "FAIL: RELEASE compile of ${tu} with -D${hook} failed without an #error guard" >&2
      cat "${OUT_BASE}/neg_tu.log" >&2
      exit 1
    fi
  done
  echo "PASS: negative compile BUILD_PROFILE_RELEASE + ${hook} fails on the TU's own #error in all ${#NEG_TUS[@]} hook/host-stub/test TUs (WP6 headers stripped)"
done

for rev_d in 0 1; do
  hook_syms="$(arm-none-eabi-nm "${OUT_BASE}/m7_rel_revd_${rev_d}"/*.o | awk 'NF>=2 {print $NF}' | grep -E '_test_|test_reset_init|_test$' || true)"
  if [[ -n "${hook_syms}" ]]; then
    echo "FAIL: hook symbols in M7 RELEASE objects (REV_D=${rev_d}): ${hook_syms}" >&2
    exit 1
  fi
  echo "PASS: no test-hook symbols in M7 RELEASE objects (REV_D=${rev_d})"
done

echo ""
echo "=== [4/7] CMake + Ninja: host tests and Cortex-M7 RELEASE ==="
for rev_d in 0 1; do
  cmake -S "${ROOT_DIR}" -B "${OUT_BASE}/cmake_host_${rev_d}" -G Ninja \
    -DKDI1_BOARD_REV_D="${rev_d}" -DKDI1_BUILD_PROFILE=DEBUG > "${OUT_BASE}/cmake_host_${rev_d}.log"
  cmake --build "${OUT_BASE}/cmake_host_${rev_d}" >> "${OUT_BASE}/cmake_host_${rev_d}.log"
  ctest --test-dir "${OUT_BASE}/cmake_host_${rev_d}" --output-on-failure >> "${OUT_BASE}/cmake_host_${rev_d}.log"
  echo "PASS: CMake host build + ctest (REV_D=${rev_d})"
  "${HEAVY_SH}" cmake -S "${ROOT_DIR}" -B "${OUT_BASE}/cmake_m7_${rev_d}" -G Ninja \
    -DCMAKE_TOOLCHAIN_FILE="${ROOT_DIR}/cmake/arm-none-eabi.cmake" \
    -DKDI1_BOARD_REV_D="${rev_d}" -DKDI1_BUILD_PROFILE=RELEASE > "${OUT_BASE}/cmake_m7_${rev_d}.log"
  "${HEAVY_SH}" cmake --build "${OUT_BASE}/cmake_m7_${rev_d}" >> "${OUT_BASE}/cmake_m7_${rev_d}.log"
  echo "PASS: CMake Cortex-M7 RELEASE build (REV_D=${rev_d})"
done

echo ""
echo "=== KC-01 / KC-04 guard: no osal_critical_* and no OSAL_WAIT_FOREVER in WP6 code ==="
kc_rc=0
rg -n "osal_critical_|OSAL_WAIT_FOREVER" "${ROOT_DIR}/src" "${ROOT_DIR}/include" || kc_rc=$?
if [[ "${kc_rc}" -eq 0 ]]; then
  echo "FAIL: forbidden OSAL primitive used" >&2
  exit 1
elif [[ "${kc_rc}" -eq 1 ]]; then
  echo "PASS: no osal_critical_* / OSAL_WAIT_FOREVER in src/ or include/"
else
  echo "FAIL: KC guard rg error ${kc_rc}" >&2
  exit 1
fi

# Sweep pattern assembled from fragments so this script does not match itself.
SWEEP_RE="$(printf '%s%s|' stein metz; printf '%s%s|' steen metz; printf '%s%s|' m c0; printf '%s%s|' m c_if; printf '\\b%s%s|' m c_; printf '\\b%s%s\\b|' m c; printf '%s%s|' av alanche; printf '/%s/%s|' home box; printf '/%s|' workspace; printf '%s-%s' sand data)"

echo ""
echo "=== [5/7] Naming / path sweep ==="
if rg --hidden -i "$SWEEP_RE" \
     --glob '!**/out_host/**' "${ROOT_DIR}"; then
  echo "FAIL: naming/path sweep found hits" >&2
  exit 1
else
  echo "PASS: naming/path sweep 0 hits"
fi

echo ""
echo "=== [6/7] Contract copies unchanged ==="
( cd "${ROOT_DIR}" && grep -E '^[0-9a-f]{64}  ' contracts/CONTRACTS_VERSION | sha256sum -c --quiet )
echo "PASS: contract copies match recorded sha256"

echo ""
echo "=== [7/7] Shared WP gate (FR-12 strict, reverse DEV check, coverage, naming sweep, cleanup) ==="
bash "${CI_GATE}" --wp service --root "${ROOT_DIR}" \
  --allowlist "${ALLOWLIST}" \
  --deviations "${ROOT_DIR}/docs/deviations.md" \
  --dev-prefix DEV-6 \
  --coverage-dir "${OUT_BASE}/revd_0" \
  --coverage-dir "${OUT_BASE}/revd_1" \
  --cppcheck-report "${OUT_BASE}/cppcheck_revd_0.txt" --cppcheck-report "${OUT_BASE}/cppcheck_revd_1.txt" \
  || exit 1

echo ""
echo "=== WP6 gate passed ==="
# WP2-FR-13: out_host is removed by the shared gate EXIT trap.
