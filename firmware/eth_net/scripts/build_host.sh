#!/usr/bin/env bash
set -euo pipefail

# KDI-1 WP5 Ethernet gate (Phase B). Resolves paths via pwd -P; no absolute paths.
ROOT_DIR="$(cd -P -- "$(dirname -- "$0")/.." && pwd -P)"
# Tool locations: sibling directories by default; overridable (WP5-05).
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

# Shared WP gate (Lead ask-54txai): sourced for the cleanup helper.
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

STRICT_CFLAGS=(
  -std=c11 -Wall -Wextra -Werror -pedantic -Wconversion -Wsign-conversion
  -Wshadow -Wstrict-prototypes -Wmissing-prototypes -Wundef -Wcast-qual
  -Wcast-align -Wdouble-promotion -Wformat=2 -fno-common -fstack-usage
)
INC=(-I"${ROOT_DIR}/tests" -I"${ROOT_DIR}/include" -I"${ROOT_DIR}/src" -I"${ROOT_DIR}/contracts/include" -I"${ROOT_DIR}/contracts/stubs")
MOD_SRCS=(
  "${ROOT_DIR}/src/drv_dp83tc812.c"
  "${ROOT_DIR}/src/drv_eth_mac.c"
  "${ROOT_DIR}/src/svc_eth.c"
)
STUB_SRCS=(
  "${ROOT_DIR}/contracts/stubs/osal_stub.c"
  "${ROOT_DIR}/contracts/stubs/supervision_if_stub.c"
  "${ROOT_DIR}/tests/fakes/eth_bsp_fake.c"
)

echo "=== [1/7] Public header compile checks ==="
for hdr in eth_if.h drv_dp83tc812.h drv_eth_mac.h svc_eth.h; do
  one="${OUT_BASE}/hdr_${hdr%.h}.c"
  printf '#include "%s"\nint hdr_chk(void);\nint hdr_chk(void) { return 0; }\n' "${hdr}" > "${one}"
  gcc "${STRICT_CFLAGS[@]}" -O0 -DBUILD_PROFILE_RELEASE "${INC[@]}" -c "${one}" -o "${OUT_BASE}/hdr_${hdr%.h}.o"
done
all="${OUT_BASE}/hdr_all.c"
printf '#include "bsp_config.h"\n#include "eth_if.h"\n#include "osal.h"\n#include "supervision_if.h"\n#include "drv_dp83tc812.h"\n#include "drv_eth_mac.h"\n#include "svc_eth.h"\nint hdr_all(void);\nint hdr_all(void) { return 0; }\n' > "${all}"
gcc "${STRICT_CFLAGS[@]}" -O0 -DBUILD_PROFILE_RELEASE "${INC[@]}" -c "${all}" -o "${OUT_BASE}/hdr_all.o"
echo "PASS: contract eth_if.h and WP5 public headers compile clean under -Werror"

echo ""
echo "=== [2/7] Host Unity tests, line/branch/MCDC coverage, REV_D matrix ==="
# WP5-05: WP5 has no KDI1_BOARD_REV_D-dependent code; both values are still built
# and tested so the matrix is exercised.
for rev_d in 0 1; do
B="${OUT_BASE}/host_d${rev_d}"
mkdir -p "${B}"
objs=()
for src in "${MOD_SRCS[@]}"; do
  base="$(basename "${src}" .c)"
  gcc "${STRICT_CFLAGS[@]}" -O0 -g -fprofile-arcs -ftest-coverage -fcondition-coverage     -DBUILD_PROFILE_DEBUG -DETH_NET_HOST_TEST -DKDI1_BOARD_REV_D="${rev_d}" "${INC[@]}" -c "${src}" -o "${B}/${base}.o"
  objs+=("${B}/${base}.o")
done
for src in "${STUB_SRCS[@]}"; do
  base="$(basename "${src}" .c)"
  gcc -std=c11 -O0 -g -DBUILD_PROFILE_DEBUG -DKDI1_BOARD_REV_D="${rev_d}" "${INC[@]}" -c "${src}" -o "${B}/${base}.o"
  objs+=("${B}/${base}.o")
done
gcc -std=c11 -O0 -g -I"${ROOT_DIR}/tests/unity" -c "${ROOT_DIR}/tests/unity/unity.c" -o "${B}/unity.o"
gcc -std=c11 -O0 -g -Wall -Wextra -Werror -DBUILD_PROFILE_DEBUG -DETH_NET_HOST_TEST -DKDI1_BOARD_REV_D="${rev_d}" "${INC[@]}"   -I"${ROOT_DIR}/tests/unity" -c "${ROOT_DIR}/tests/test_eth_net_phase_a.c" -o "${B}/test.o"
gcc -fprofile-arcs -ftest-coverage "${objs[@]}" "${B}/unity.o" "${B}/test.o" -o "${B}/test_eth_net_phase_a"
echo "--- REV_D=${rev_d} ---"
"${B}/test_eth_net_phase_a"

( cd "${ROOT_DIR}" && gcovr --root "${ROOT_DIR}" --object-directory "${B}" "${B}" --filter "${ROOT_DIR}/src/"     --txt-metric branch --print-summary --fail-under-line 100 --fail-under-branch 100 )

done

echo ""
echo "=== [3/7] clang-tidy (cert-*, bugprone-*) with --header-filter, host REV_D=0 and REV_D=1 ==="
for rev_d in 0 1; do
  clang-tidy --checks='-*,cert-*,bugprone-*,-bugprone-easily-swappable-parameters' \
    --header-filter="^${ROOT_DIR}/(include|src)/.*" --warnings-as-errors='*' "${MOD_SRCS[@]}" \
    -- -std=c11 -DBUILD_PROFILE_DEBUG -DKDI1_BOARD_REV_D="${rev_d}" "${INC[@]}"
  echo "PASS: clang-tidy clean (host REV_D=${rev_d})"
done

echo ""
echo "=== [4/7] cppcheck exhaustive + misra via heavy.sh (REV_D=0, REV_D=1) ==="
# WP5 has no REV_D-dependent code; both reports are produced and handed to the shared gate.
for rev_d in 0 1; do
  "${HEAVY_SH}" cppcheck --enable=all --std=c11 --check-level=exhaustive --inline-suppr \
    --suppress=missingIncludeSystem --addon=/usr/lib/x86_64-linux-gnu/cppcheck/addons/misra.py \
    -DBUILD_PROFILE_DEBUG -DKDI1_BOARD_REV_D="${rev_d}" "${INC[@]}" "${MOD_SRCS[@]}" > "${OUT_BASE}/cppcheck_d${rev_d}.txt" 2>&1
done
echo ""
echo "=== [4b/7] Target-config analysis: cppcheck + MISRA and clang-tidy, ETH_NET_TARGET_STM32H7, REV_D=0 and REV_D=1 ==="
for rev_d in 0 1; do
  echo "--- target clang-tidy (REV_D=${rev_d}) ---"
  clang-tidy --checks='-*,cert-*,bugprone-*,-bugprone-easily-swappable-parameters' \
    --header-filter="^${ROOT_DIR}/(include|src)/.*" --warnings-as-errors='*' "${MOD_SRCS[@]}" \
    -- -std=c11 -DBUILD_PROFILE_RELEASE -DETH_NET_TARGET_STM32H7 -DKDI1_BOARD_REV_D="${rev_d}" "${INC[@]}"
  echo "PASS: clang-tidy clean (target REV_D=${rev_d})"
  echo "--- target cppcheck --addon=misra (REV_D=${rev_d}) ---"
  "${HEAVY_SH}" cppcheck --enable=all --std=c11 --check-level=exhaustive --inline-suppr \
    --suppress=missingIncludeSystem --addon=/usr/lib/x86_64-linux-gnu/cppcheck/addons/misra.py \
    -DBUILD_PROFILE_RELEASE -DETH_NET_TARGET_STM32H7 -DKDI1_BOARD_REV_D="${rev_d}" "${INC[@]}" "${MOD_SRCS[@]}" > "${OUT_BASE}/cppcheck_target_d${rev_d}.txt" 2>&1
done

echo ""
echo "=== [5/7] Cortex-M7 -O2 -DBUILD_PROFILE_RELEASE compile via heavy.sh ==="
M7="${OUT_BASE}/m7"
mkdir -p "${M7}"
for rev_d in 0 1; do
for src in "${MOD_SRCS[@]}"; do
  base="$(basename "${src}" .c)"
  "${HEAVY_SH}" arm-none-eabi-gcc "${STRICT_CFLAGS[@]}" -mcpu=cortex-m7 -mthumb -mfpu=fpv5-d16 -mfloat-abi=hard \
    -O2 -ffunction-sections -fdata-sections -DBUILD_PROFILE_RELEASE -DETH_NET_TARGET_STM32H7 -DKDI1_BOARD_REV_D="${rev_d}" \
    "${INC[@]}" -c "${src}" -o "${M7}/${base}_d${rev_d}.o"
done
arm-none-eabi-objdump -h "${M7}/drv_eth_mac_d${rev_d}.o" | grep -E 'kdi1_eth_dma' || { echo "FAIL: ETH DMA sections missing" >&2; exit 1; }
arm-none-eabi-objdump -h "${M7}/svc_eth_d${rev_d}.o" | grep -E 'kdi1_eth_net_data' || { echo "FAIL: eth_net data section missing" >&2; exit 1; }
echo "PASS: Cortex-M7 REV_D=${rev_d} compile clean; WP5 sections present"
done
echo "PASS: Cortex-M7 -O2 RELEASE compile clean; WP5 sections present"

echo ""
echo "=== [6/7] CMake + Ninja host build and test ==="
cmake -S "${ROOT_DIR}" -B "${OUT_BASE}/cmake" -G Ninja -DCMAKE_BUILD_TYPE=Debug > "${OUT_BASE}/cmake.log" 2>&1
cmake --build "${OUT_BASE}/cmake" >> "${OUT_BASE}/cmake.log" 2>&1
( cd "${OUT_BASE}/cmake" && ctest --output-on-failure >> "${OUT_BASE}/cmake.log" 2>&1 )
echo "PASS: CMake/Ninja build and ctest"

echo ""
echo "=== [7/7] Shared WP gate (FR-12 strict, reverse DEV check, coverage, naming sweep, cleanup) ==="
bash "${CI_GATE}" --wp eth_net --root "${ROOT_DIR}" \
  --allowlist "${ALLOWLIST}" \
  --deviations "${ROOT_DIR}/docs/deviations.md" \
  --dev-prefix DEV-5 \
  --coverage-dir "${OUT_BASE}/host_d0" \
  --coverage-dir "${OUT_BASE}/host_d1" \
  --cppcheck-report "${OUT_BASE}/cppcheck_d0.txt" --cppcheck-report "${OUT_BASE}/cppcheck_d1.txt" \
  --cppcheck-report "${OUT_BASE}/cppcheck_target_d0.txt" --cppcheck-report "${OUT_BASE}/cppcheck_target_d1.txt" \
  || exit 1

echo ""
echo "=== WP5 gate passed ==="
