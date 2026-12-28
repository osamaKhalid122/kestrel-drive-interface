#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd -P -- "$(dirname -- "$0")/.." && pwd -P)"
if [ -d "$ROOT_DIR/../ci" ]; then
    KDI1_BASE="$(cd -P -- "$ROOT_DIR/.." && pwd -P)"
elif [ -d "$ROOT_DIR/../../ci" ]; then
    KDI1_BASE="$(cd -P -- "$ROOT_DIR/../.." && pwd -P)"
else
    echo "ERROR: Cannot locate KDI-1 root (ci/) from $ROOT_DIR" >&2
    exit 1
fi
export KDI1_ROOT="${KDI1_ROOT:-$KDI1_BASE}"
KDI1_TOOLS="${KDI1_TOOLS:-$KDI1_BASE/tools}"
KDI1_CI="${KDI1_CI:-$KDI1_BASE/ci}"
SAFETY_CTRL_DIR="${SAFETY_CTRL_DIR:-$KDI1_BASE/safety_ctrl}"
CAN_INV_DIR="${CAN_INV_DIR:-$KDI1_BASE/can_inv}"
VBAT_DIR="${VBAT_DIR:-$KDI1_BASE/vbat}"
HEAVY="$KDI1_TOOLS/heavy.sh"
CI_GATE="$KDI1_CI/scripts/kdi1_wp_gate.sh"
OUT_BASE="$ROOT_DIR/out_host"
ALLOWLIST="$ROOT_DIR/scripts/cppcheck_allowlist.txt"
DEVIATIONS_MD="$ROOT_DIR/docs/deviations.md"

if [ ! -x "$HEAVY" ]; then
    echo "ERROR: Missing heavy-job lock wrapper at $HEAVY" >&2
    exit 1
fi
if [ ! -f "$CI_GATE" ]; then
    echo "ERROR: Missing shared WP gate at $CI_GATE" >&2
    exit 1
fi

# Install EXIT cleanup trap via shared gate (Lead ask-54txai)
# shellcheck source=/dev/null
source "$CI_GATE"
kdi1_gate_install_cleanup "$OUT_BASE"

rm -rf "$OUT_BASE"
mkdir -p "$OUT_BASE"

WARN_FLAGS=(
    -std=c11 -Wall -Wextra -Werror -pedantic
    -Wconversion -Wsign-conversion -Wshadow
    -Wstrict-prototypes -Wmissing-prototypes
    -Wundef -Wcast-qual -Wcast-align
    -Wdouble-promotion -Wformat=2
    -fno-common
)

WP1_P1_SRCS=(
    "$ROOT_DIR/src/bsp_mpu.c"
    "$ROOT_DIR/src/bsp_clock.c"
    "$ROOT_DIR/src/bsp_pins.c"
)

WP1_P2_BASE_SRCS=(
    "$ROOT_DIR/src/bsp_svc.c"
    "$ROOT_DIR/src/bsp_svc_stubs_host.c"
    "$ROOT_DIR/src/bsp_rtos_port.c"
    "$ROOT_DIR/src/bsp_verdict_q.c"
    "$ROOT_DIR/src/bsp_iwdg.c"
    "$ROOT_DIR/src/bsp_reset_reason.c"
    "$ROOT_DIR/src/bsp_selftest.c"
    "$ROOT_DIR/src/bsp_config_block.c"
    "$ROOT_DIR/src/bsp_mpu_tasks.c"
    "$ROOT_DIR/src/bsp_eth.c"
    "$ROOT_DIR/src/bsp_vbat.c"
    "$ROOT_DIR/src/osal_freertos_mpu.c"
)

WP1_SRCS=(
    "${WP1_P1_SRCS[@]}"
    "${WP1_P2_BASE_SRCS[@]}"
    "$ROOT_DIR/src/ext_wdg_if.c"
)

WP1_M7_SRCS=()
for _s in "${WP1_SRCS[@]}"; do
    [ "$(basename "$_s")" = "bsp_svc_stubs_host.c" ] && continue
    WP1_M7_SRCS+=("$_s")
done
WP1_M7_SRCS+=("$ROOT_DIR/src/bsp_svc_stubs.S")

# Declared third-party analysis exclusion (DEV-107: COTS FreeRTOS-Kernel V11.3.3; include/FreeRTOSConfig.h stays in scope)
WP1_ANALYSIS_EXCLUDES=("third_party/freertos")
# WP1-P2D-01: Static-analysis TU set covering 100% of CMakeLists.txt production sources + integration/startup TUs
WP1_ANALYSIS_SRCS=(
    "${WP1_SRCS[@]}"
    "$ROOT_DIR/src/app_init.c"
    "$ROOT_DIR/src/wp1_wp2_integration.c"
    "$ROOT_DIR/src/startup_phase1.c"
)
# WP1-CD-03: Derive/verify WP1_ANALYSIS_SRCS against CMakeLists.txt AND src/*.c on disk (+ negative self-test)
verify_analysis_set() {
    local check_dir="$1"
    shift
    local ana_list=("$@")
    for disk_c in "$check_dir"/src/*.c; do
        [ -f "$disk_c" ] || continue
        local found_c=0
        for ana_c in "${ana_list[@]}"; do
            if [ "$(basename "$disk_c")" = "$(basename "$ana_c")" ]; then found_c=1; break; fi
        done
        if [ "$found_c" -eq 0 ]; then
            echo "FAIL: Production source missing from WP1_ANALYSIS_SRCS: $disk_c" >&2
            return 1
        fi
    done
    while IFS= read -r cm_c; do
        [ -n "$cm_c" ] || continue
        local found_c=0
        for ana_c in "${ana_list[@]}"; do
            if [ "$(basename "$cm_c")" = "$(basename "$ana_c")" ]; then found_c=1; break; fi
        done
        if [ "$found_c" -eq 0 ]; then
            echo "FAIL: CMakeLists.txt production source missing from WP1_ANALYSIS_SRCS: $cm_c" >&2
            return 1
        fi
    done < <(grep -oE 'src/[A-Za-z0-9_]+\.c' "$ROOT_DIR/CMakeLists.txt" | sort -u)
    return 0
}
verify_analysis_set "$ROOT_DIR" "${WP1_ANALYSIS_SRCS[@]}"
# Negative test: dummy unanalysed src/*.c MUST fail verify_analysis_set
mkdir -p "$OUT_BASE/neg_ana/src"
touch "$OUT_BASE/neg_ana/src/dummy_unanalysed_tu.c"
if verify_analysis_set "$OUT_BASE/neg_ana" "${WP1_ANALYSIS_SRCS[@]}" 2>/dev/null; then
    echo "FAIL: WP1-CD-03 negative analysis-set test unexpectedly passed!" >&2
    exit 1
fi
rm -rf "$OUT_BASE/neg_ana"
echo "WP1-CD-03 verified: 100% of CMakeLists.txt & src/*.c TUs in WP1_ANALYSIS_SRCS (+ negative test passed)."

WP1_TARGET_ANALYSIS_SRCS=(
    "$ROOT_DIR/src/bsp_mpu.c"
    "$ROOT_DIR/src/bsp_clock.c"
    "$ROOT_DIR/src/bsp_pins.c"
    "$ROOT_DIR/src/bsp_svc.c"
    "$ROOT_DIR/src/bsp_rtos_port.c"
    "$ROOT_DIR/src/bsp_verdict_q.c"
    "$ROOT_DIR/src/bsp_iwdg.c"
    "$ROOT_DIR/src/bsp_reset_reason.c"
    "$ROOT_DIR/src/bsp_selftest.c"
    "$ROOT_DIR/src/bsp_config_block.c"
    "$ROOT_DIR/src/bsp_mpu_tasks.c"
    "$ROOT_DIR/src/bsp_eth.c"
    "$ROOT_DIR/src/bsp_vbat.c"
    "$ROOT_DIR/src/osal_freertos_mpu.c"
    "$ROOT_DIR/src/ext_wdg_if.c"
    "$ROOT_DIR/src/app_init.c"
    "$ROOT_DIR/src/wp1_wp2_integration.c"
    "$ROOT_DIR/src/startup_phase1.c"
)
ANALYSIS_EXTRA_INCS=(-I"$SAFETY_CTRL_DIR/include" -I"$CAN_INV_DIR/include" -I"$VBAT_DIR/include")

M7_FLAGS=(
    -mcpu=cortex-m7 -mthumb -mfpu=fpv5-d16 -mfloat-abi=hard
    -ffunction-sections -fdata-sections -fstack-usage
)

VBAT_IF_SHA="$(sha256sum "$ROOT_DIR/include/vbat_bsp_if.h" | awk '{print $1}')"
if [ "$VBAT_IF_SHA" != "9a8ab4a6ef8425d4c8fbf6f1687b50a79e1f09c80da82cc4f16d02b8dbb2ee91" ]; then
    echo "FAIL: include/vbat_bsp_if.h sha256 mismatch: $VBAT_IF_SHA" >&2
    exit 1
fi
echo "Verified vendored include/vbat_bsp_if.h sha256: $VBAT_IF_SHA"
bash "$ROOT_DIR/scripts/check_freertos_vendor.sh" --self-test

echo "=== [1/9] Standalone C99 & C11 Header Self-Containment (WP1-07) ==="
for h in "$ROOT_DIR"/include/*.h; do
    bn="$(basename "$h")"
    for std in c99 c11; do
        for rev_d in 0 1; do
            printf '#include "%s"\nint kdi1_hdr_check_dummy;\n' "$bn" | \
                gcc -std="$std" -Wall -Wextra -Werror -pedantic -I"$ROOT_DIR/include" -I"$ROOT_DIR/contracts/include" \
                -DBUILD_PROFILE_RELEASE=1 -DKDI1_BOARD_REV_D="$rev_d" -x c -c - -o "$OUT_BASE/hdr_${bn}_${std}_d${rev_d}_host.o"
            printf '#include "%s"\nint kdi1_hdr_check_dummy;\n' "$bn" | \
                arm-none-eabi-gcc -mcpu=cortex-m7 -mthumb -std="$std" -Wall -Wextra -Werror -pedantic \
                -I"$ROOT_DIR/include" -I"$ROOT_DIR/contracts/include" \
                -DBUILD_PROFILE_RELEASE=1 -DKDI1_BOARD_REV_D="$rev_d" -x c -c - -o "$OUT_BASE/hdr_${bn}_${std}_d${rev_d}_m7.o"
        done
    done
done
echo "All public headers pass standalone -std=c99 and -std=c11 on host & Cortex-M7."

echo "=== [2/9] AC-04 Negative Compile Check (RELEASE + PLATFORM_IWDG_DEBUG_FREEZE=1 MUST FAIL) ==="
if printf '#include "bsp_iwdg.h"\nint x;\n' | \
    gcc -std=c11 -I"$ROOT_DIR/include" -DBUILD_PROFILE_RELEASE=1 -DPLATFORM_IWDG_DEBUG_FREEZE=1 \
    -x c -c - -o "$OUT_BASE/ac04_neg.o" 2>/dev/null; then
    echo "ERROR: AC-04 negative compile check unexpectedly succeeded!" >&2
    exit 1
fi
echo "AC-04 negative compile check passed (RELEASE + DEBUG_FREEZE rejected)."
TEST_HOOK_DEFINES=(KDI1_TEST_HOOKS KDI1_PLATFORM_TEST_HOOKS)
HOOK_TUS=("$ROOT_DIR/src/bsp_clock.c" "$ROOT_DIR/src/bsp_svc_stubs_host.c" "$ROOT_DIR/src/bsp_mpu_tasks.c" "$ROOT_DIR/src/bsp_selftest.c" "$ROOT_DIR/src/osal_freertos_mpu.c" "$ROOT_DIR/src/bsp_vbat.c" "$ROOT_DIR/src/bsp_pins.c" "$ROOT_DIR/src/bsp_svc.c" "$ROOT_DIR/src/bsp_rtos_port.c" "$ROOT_DIR/src/bsp_mpu.c" "$ROOT_DIR/src/bsp_verdict_q.c" "$ROOT_DIR/src/bsp_iwdg.c" "$ROOT_DIR/src/bsp_eth.c" "$ROOT_DIR/tests/test_platform_phase1.c" "$ROOT_DIR/tests/test_platform_phase2.c" "$ROOT_DIR/tests/stubs/bsp_fdcan_shutdown_stub.c")
for def in "${TEST_HOOK_DEFINES[@]}"; do
    for tu in "${HOOK_TUS[@]}"; do
        if "$HEAVY" gcc -std=c11 -fsyntax-only -DBUILD_PROFILE_RELEASE=1 -D"${def}"=1 \
            -I"$ROOT_DIR/include" -I"$ROOT_DIR/contracts/include" -I"$ROOT_DIR/tests/unity" "$tu" 2>/dev/null; then
            echo "FAIL: WP1-P2-06 negative compile check passed for $tu with BUILD_PROFILE_RELEASE + $def" >&2
            exit 1
        fi
    done
done
echo "WP1-P2-06 negative compile check passed (all ${#HOOK_TUS[@]} hook/test/stub TUs rejected with BUILD_PROFILE_RELEASE + ${TEST_HOOK_DEFINES[*]})."
# L-26 R2 Negative Compile Check: SVC ID inside kernel syscall (16) or portSVC (102) MUST FAIL _Static_assert
for bad_id in 16 102; do
    if printf '#include <stdint.h>\n#include "FreeRTOSConfig.h"\n#include "mpu_syscall_numbers.h"\n#include "portmacro.h"\n_Static_assert(((%du >= (uint32_t)NUM_SYSTEM_CALLS) && (%du > (uint32_t)portSVC_SYSTEM_CALL_EXIT) && (%du <= 0xFFu)), "collision");\nint x;\n' "$bad_id" "$bad_id" "$bad_id" | \
        gcc -std=c11 -I"$ROOT_DIR/include" -I"$ROOT_DIR/src" -x c -c - -o "$OUT_BASE/svc_neg_${bad_id}.o" 2>/dev/null; then
        echo "FAIL: L-26 R2 SVC negative compile check unexpectedly succeeded for bad_id=$bad_id" >&2
        exit 1
    fi
done
echo "L-26 R2 SVC _Static_assert negative compile check passed (bad IDs 16 & 102 rejected)."
# AI-1 (ask-cuwjaa) Negative Compile Check: configTIMER_TASK_PRIORITY = 6 MUST FAIL in both C11 and C99
for std in c11 c99; do
    if printf '#include "FreeRTOSConfig.h"\nint kdi1_ai1_neg;\n' | \
        gcc -std="$std" -I"$ROOT_DIR/include" -DconfigTIMER_TASK_PRIORITY=6U -DconfigUSE_TIMERS=1 \
        -x c -c - -o "$OUT_BASE/ai1_neg_${std}.o" 2>/dev/null; then
        echo "FAIL: AI-1 negative compile check unexpectedly succeeded for std=$std configTIMER_TASK_PRIORITY=6" >&2
        exit 1
    fi
done
echo "AI-1 (ask-cuwjaa) negative compile check passed (configTIMER_TASK_PRIORITY=6 rejected in C11 & C99)."

echo "=== [3/9] CMake + Ninja Host Build & CTest Gate ==="
cmake -S "$ROOT_DIR" -B "$OUT_BASE/cmake_host" -G Ninja -DBUILD_PROFILE_RELEASE=ON -DKDI1_BOARD_REV_D=OFF >/dev/null
cmake --build "$OUT_BASE/cmake_host" >/dev/null
ctest --test-dir "$OUT_BASE/cmake_host" --output-on-failure

echo "=== [4/9] Host Unity Tests + Coverage Instrumentation (REV_D=0/REV_E=0, REV_D=1/REV_E=0, REV_D=1/REV_E=1) ==="
build_and_run_cov() {
    local rev_d="$1"
    local rev_e="$2"
    local tag="revd${rev_d}_reve${rev_e}"
    local vdir="$OUT_BASE/cov_${tag}"
    local aux="$OUT_BASE/aux_${tag}"
    mkdir -p "$vdir" "$aux"

    local common_defs=(-DBUILD_PROFILE_DEBUG=1 -DKDI1_BOARD_REV_D="$rev_d" -DKDI1_BOARD_REV_E="$rev_e" -DKDI1_PLATFORM_TEST_HOOKS=1 -DKDI1_TEST_HOOKS=1)
    local incs=(-I"$ROOT_DIR/include" -I"$ROOT_DIR/contracts/include" -I"$ROOT_DIR/tests/unity")

    # Compile Phase 1 target modules with coverage into vdir; supporting modules without coverage into aux
    local p1_objs=()
    for src in "${WP1_P1_SRCS[@]}"; do
        local bn="$(basename "$src" .c)"
        gcc "${WARN_FLAGS[@]}" -O0 -fprofile-arcs -ftest-coverage -fcondition-coverage \
            "${common_defs[@]}" "${incs[@]}" -c "$src" -o "$vdir/${bn}.o"
        p1_objs+=("$vdir/${bn}.o")
    done
    local p1_aux_objs=()
    for src in "${WP1_P2_BASE_SRCS[@]}" "$ROOT_DIR/src/ext_wdg_if.c"; do
        local bn="$(basename "$src" .c)"
        gcc "${WARN_FLAGS[@]}" -O0 "${common_defs[@]}" "${incs[@]}" -c "$src" -o "$aux/p1_${bn}.o"
        p1_aux_objs+=("$aux/p1_${bn}.o")
    done
    gcc -std=c11 -O0 -Wall -Wextra -Werror "${common_defs[@]}" "${incs[@]}" -c "$ROOT_DIR/tests/test_platform_phase1.c" -o "$aux/test_p1.o"
    gcc -std=c11 -O0 -I"$ROOT_DIR/tests/unity" -c "$ROOT_DIR/tests/unity/unity.c" -o "$aux/unity.o"
    gcc -fprofile-arcs -ftest-coverage "${p1_objs[@]}" "${p1_aux_objs[@]}" "$aux/test_p1.o" "$aux/unity.o" -o "$aux/test_p1"
    "$aux/test_p1"

    # Compile Phase 2 target modules with coverage into vdir; supporting Phase 1 modules without coverage into aux
    local p2_cov_srcs=("${WP1_P2_BASE_SRCS[@]}" "$ROOT_DIR/src/app_init.c")
    local p2_aux_srcs=("${WP1_P1_SRCS[@]}")
    if [ "$rev_e" = "1" ]; then
        p2_cov_srcs+=("$ROOT_DIR/src/ext_wdg_if.c")
    else
        p2_aux_srcs+=("$ROOT_DIR/src/ext_wdg_if.c")
    fi

    local p2_objs=()
    for src in "${p2_cov_srcs[@]}"; do
        local bn="$(basename "$src" .c)"
        gcc "${WARN_FLAGS[@]}" -O0 -fprofile-arcs -ftest-coverage -fcondition-coverage \
            "${common_defs[@]}" "${incs[@]}" -c "$src" -o "$vdir/${bn}.o"
        p2_objs+=("$vdir/${bn}.o")
    done
    local p2_aux_objs=()
    for src in "${p2_aux_srcs[@]}"; do
        local bn="$(basename "$src" .c)"
        gcc "${WARN_FLAGS[@]}" -O0 "${common_defs[@]}" "${incs[@]}" -c "$src" -o "$aux/p2_${bn}.o"
        p2_aux_objs+=("$aux/p2_${bn}.o")
    done
    gcc -std=c11 -O0 -Wall -Wextra -Werror "${common_defs[@]}" "${incs[@]}" -c "$ROOT_DIR/tests/test_platform_phase2.c" -o "$aux/test_p2.o"
    gcc -fprofile-arcs -ftest-coverage "${p2_objs[@]}" "${p2_aux_objs[@]}" "$aux/test_p2.o" "$aux/unity.o" -o "$aux/test_p2"
    "$aux/test_p2"
}

build_and_run_cov 0 0
build_and_run_cov 1 0
build_and_run_cov 1 1

echo "=== [4b/9] Mandatory ASan + UBSan Host Test Stage (WP1-P2-03) ==="
ASAN_DIR="$OUT_BASE/asan_ubsan"
mkdir -p "$ASAN_DIR"
for combo in "0 0" "1 0" "1 1"; do
    set -- $combo
    rev_d="$1"; rev_e="$2"
    "$HEAVY" gcc "${WARN_FLAGS[@]}" -O1 -g -fno-omit-frame-pointer \
        -fsanitize=address,undefined -fno-sanitize-recover=all \
        -DBUILD_PROFILE_DEBUG=1 -DKDI1_PLATFORM_TEST_HOOKS=1 -DKDI1_TEST_HOOKS=1 \
        -DKDI1_BOARD_REV_D="$rev_d" -DKDI1_BOARD_REV_E="$rev_e" \
        -I"$ROOT_DIR/include" -I"$ROOT_DIR/contracts/include" -I"$ROOT_DIR/tests/unity" \
        "${WP1_SRCS[@]}" "$ROOT_DIR/tests/unity/unity.c" "$ROOT_DIR/tests/test_platform_phase1.c" \
        -o "$ASAN_DIR/test_p1_d${rev_d}_e${rev_e}"
    "$ASAN_DIR/test_p1_d${rev_d}_e${rev_e}"

    "$HEAVY" gcc "${WARN_FLAGS[@]}" -O1 -g -fno-omit-frame-pointer \
        -fsanitize=address,undefined -fno-sanitize-recover=all \
        -DBUILD_PROFILE_DEBUG=1 -DKDI1_PLATFORM_TEST_HOOKS=1 -DKDI1_TEST_HOOKS=1 \
        -DKDI1_BOARD_REV_D="$rev_d" -DKDI1_BOARD_REV_E="$rev_e" \
        -I"$ROOT_DIR/include" -I"$ROOT_DIR/contracts/include" -I"$ROOT_DIR/tests/unity" \
        "${WP1_SRCS[@]}" "$ROOT_DIR/src/app_init.c" "$ROOT_DIR/tests/unity/unity.c" "$ROOT_DIR/tests/test_platform_phase2.c" \
        -o "$ASAN_DIR/test_p2_d${rev_d}_e${rev_e}"
    "$ASAN_DIR/test_p2_d${rev_d}_e${rev_e}"
done

echo "=== [5/9] Multi-Config clang-tidy Static Analysis (Host & M7 Target, REV_D=0 & REV_D=1) ==="
if [ -d /usr/include/newlib ]; then ARM_NEWLIB_INC="/usr/include/newlib"; else ARM_NEWLIB_INC="/usr/arm-none-eabi/include"; fi
for rev_d in 0 1; do
    clang-tidy --header-filter="$ROOT_DIR/include/.*" --warnings-as-errors='*' \
        -checks='-*,cert-*,bugprone-*,-bugprone-easily-swappable-parameters' \
        "${WP1_ANALYSIS_SRCS[@]}" -- \
        -std=c11 -I"$ROOT_DIR/include" -I"$ROOT_DIR/contracts/include" "${ANALYSIS_EXTRA_INCS[@]}" \
        -isystem "$ROOT_DIR/third_party/freertos/include" -isystem "$ROOT_DIR/third_party/freertos/portable/GCC/ARM_CM4_MPU" \
        -DBUILD_PROFILE_RELEASE=1 -DKDI1_BOARD_REV_D="$rev_d" -DKDI1_BOARD_REV_E="$rev_d" -DKDI1_HOST_BUILD=1
    clang-tidy --header-filter="$ROOT_DIR/include/.*" --warnings-as-errors='*' \
        -checks='-*,cert-*,bugprone-*,-bugprone-easily-swappable-parameters' \
        "${WP1_TARGET_ANALYSIS_SRCS[@]}" -- \
        -std=c11 --target=arm-none-eabi -mcpu=cortex-m7 -mthumb -isystem "$ARM_NEWLIB_INC" \
        -I"$ROOT_DIR/include" -I"$ROOT_DIR/contracts/include" "${ANALYSIS_EXTRA_INCS[@]}" \
        -isystem "$ROOT_DIR/third_party/freertos/include" -isystem "$ROOT_DIR/third_party/freertos/portable/GCC/ARM_CM4_MPU" \
        -DBUILD_PROFILE_RELEASE=1 -DKDI1_BOARD_REV_D="$rev_d" -DKDI1_BOARD_REV_E="$rev_d" -DPLATFORM_TARGET_STM32H7=1
done
echo "clang-tidy (4 configs: host/target x REV_D=0/1): 0 warnings."

echo "=== [6/9] Multi-Config Exhaustive cppcheck + MISRA C:2012 (Host & M7 Target, REV_D=0 & REV_D=1, via heavy.sh) ==="
CPP_LOG="$OUT_BASE/cppcheck_raw.txt"
: > "$CPP_LOG"
for rev_d in 0 1; do
    "$HEAVY" cppcheck --enable=all --check-level=exhaustive --inline-suppr \
        --suppress=missingIncludeSystem --suppress=unusedFunction --suppress=unmatchedSuppression --suppress='*:*/third_party/*' \
        --addon=misra.py \
        -I"$ROOT_DIR/include" -I"$ROOT_DIR/contracts/include" "${ANALYSIS_EXTRA_INCS[@]}" \
        -DBUILD_PROFILE_RELEASE=1 -DKDI1_BOARD_REV_D="$rev_d" -DKDI1_BOARD_REV_E="$rev_d" -DKDI1_HOST_BUILD=1 \
        "${WP1_ANALYSIS_SRCS[@]}" >> "$CPP_LOG" 2>&1
    "$HEAVY" cppcheck --enable=all --check-level=exhaustive --inline-suppr \
        --suppress=missingIncludeSystem --suppress=unusedFunction --suppress=unmatchedSuppression --suppress='*:*/third_party/*' \
        --addon=misra.py \
        -I"$ROOT_DIR/include" -I"$ROOT_DIR/contracts/include" "${ANALYSIS_EXTRA_INCS[@]}" \
        -DBUILD_PROFILE_RELEASE=1 -DKDI1_BOARD_REV_D="$rev_d" -DKDI1_BOARD_REV_E="$rev_d" -DPLATFORM_TARGET_STM32H7=1 \
        "${WP1_TARGET_ANALYSIS_SRCS[@]}" >> "$CPP_LOG" 2>&1
done

echo "=== [7/9] CMake + Ninja Cortex-M7 Cross-Build (REV_D=1, REV_E=1, via heavy.sh) ==="
"$HEAVY" cmake -S "$ROOT_DIR" -B "$OUT_BASE/cmake_m7" -G Ninja \
    -DCMAKE_TOOLCHAIN_FILE="$ROOT_DIR/cmake/arm-none-eabi.cmake" \
    -DPLATFORM_TARGET_STM32H7=ON -DBUILD_PROFILE_RELEASE=ON -DKDI1_BOARD_REV_D=ON -DKDI1_BOARD_REV_E=ON >/dev/null
"$HEAVY" cmake --build "$OUT_BASE/cmake_m7" >/dev/null
arm-none-eabi-size "$OUT_BASE/cmake_m7/kdi1_platform_phase2.elf"
# L-26 R2 & R4: Verify strong 'T' symbols for vPortSetupTimerInterrupt and SVC_Handler in M7 ELF
arm-none-eabi-nm "$OUT_BASE/cmake_m7/kdi1_platform_phase2.elf" | grep -E " T vPortSetupTimerInterrupt$" >/dev/null || { echo "FAIL: vPortSetupTimerInterrupt not strong T in M7 ELF" >&2; exit 1; }
arm-none-eabi-nm "$OUT_BASE/cmake_m7/kdi1_platform_phase2.elf" | grep -E " T SVC_Handler$" >/dev/null || { echo "FAIL: SVC_Handler not strong T in M7 ELF" >&2; exit 1; }
echo "L-26 R2/R4 verified strong T symbols: vPortSetupTimerInterrupt & SVC_Handler."
# L-26 R5 Negative Linker ASSERT checks (non-power-of-two size 12K and misaligned base 0x20001000 MUST FAIL)
if arm-none-eabi-gcc "${M7_FLAGS[@]}" -O2 -nostdlib -T"$ROOT_DIR/linker/stm32h723vg.ld" \
    -Wl,--defsym=__privileged_data_span__=12288 \
    "$OUT_BASE/cmake_m7/CMakeFiles/kdi1_platform_phase2.elf.dir/src/startup_phase1.c.obj" \
    "$OUT_BASE/cmake_m7/libkdi1_platform.a" -lgcc -o "$OUT_BASE/ld_neg_pow2.elf" 2>/dev/null; then
    echo "FAIL: L-26 R5 negative linker check (non-power-of-two 12K) unexpectedly succeeded!" >&2
    exit 1
fi
if arm-none-eabi-gcc "${M7_FLAGS[@]}" -O2 -nostdlib -T"$ROOT_DIR/linker/stm32h723vg.ld" \
    -Wl,--defsym=__privileged_data_base__=0x20001000 \
    "$OUT_BASE/cmake_m7/CMakeFiles/kdi1_platform_phase2.elf.dir/src/startup_phase1.c.obj" \
    "$OUT_BASE/cmake_m7/libkdi1_platform.a" -lgcc -o "$OUT_BASE/ld_neg_align.elf" 2>/dev/null; then
    echo "FAIL: L-26 R5 negative linker check (misaligned 0x20001000) unexpectedly succeeded!" >&2
    exit 1
fi
echo "L-26 R5 negative linker ASSERT checks passed (non-power-of-two 12K & misaligned 0x20001000 rejected)."

echo "=== [8/9] Disassembly Gate: LCKR 3-Write Sequence + Zero GPIOx_ODR Writes (WP1-10) ==="
arm-none-eabi-objdump -d "$OUT_BASE/cmake_m7/CMakeFiles/kdi1_platform.dir/src/bsp_pins.c.obj" > "$OUT_BASE/m7.disasm"
python3 - "$OUT_BASE/m7.disasm" << 'PYEOF'
import re, sys
text = open(sys.argv[1]).read()
m = re.search(r"<bsp_gpio_lock_port>:(.*?)(?:\n\n|\Z)", text, re.S)
if not m:
    print("ERROR: bsp_gpio_lock_port not found in disassembly", file=sys.stderr)
    sys.exit(1)
body = m.group(1)
str_lckr = len(re.findall(r"\bstr\b.*#28\]", body))
ldr_lckr = len(re.findall(r"\bldr\b.*#28\]", body))
str_odr  = len(re.findall(r"\bstr\b.*#20\]", body))
print(f"bsp_gpio_lock_port disasm: str LCKR(#28)={str_lckr}, ldr LCKR(#28)={ldr_lckr}, str ODR(#20)={str_odr}")
if str_lckr != 3 or ldr_lckr < 2 or str_odr != 0:
    print("ERROR (WP1-10/M1): LCKR sequence or ODR-free invariant violated!", file=sys.stderr)
    sys.exit(1)
PYEOF

echo "=== [9/9] Linked WP1 + WP2 + WP3 + WP4 Cortex-M7 -O2 RELEASE Integration Build + Shared WP Gate ==="
WP3_SRCS=(
    "$VBAT_DIR/src/vbat_core.c"
    "$VBAT_DIR/src/vbat_scale.c"
    "$VBAT_DIR/src/vbat_snapshot.c"
    "$VBAT_DIR/src/drv_adc.c"
    "$VBAT_DIR/src/drv_adc_run.c"
    "$VBAT_DIR/src/drv_adc_hw_target.c"
)
WP4_SRCS=(
    "$CAN_INV_DIR/src/can_inv_bit_timing.c"
    "$CAN_INV_DIR/src/can_inv_codec.c"
    "$CAN_INV_DIR/src/can_inv_bus_silent.c"
    "$CAN_INV_DIR/src/drv_fdcan.c"
    "$CAN_INV_DIR/src/can_inv_core.c"
    "$CAN_INV_DIR/src/inverter_if_impl.c"
    "$CAN_INV_DIR/src/can_inv_task.c"
    "$CAN_INV_DIR/src/fdcan_hw_stm32.c"
)
WP2_SRCS=(
    "$SAFETY_CTRL_DIR/src/safety_ram_sm3.c"
    "$SAFETY_CTRL_DIR/src/program_flow.c"
    "$SAFETY_CTRL_DIR/src/watchdog_gate.c"
    "$SAFETY_CTRL_DIR/src/lv_output.c"
    "$SAFETY_CTRL_DIR/src/lv_state_machine.c"
    "$SAFETY_CTRL_DIR/src/safety_ctrl.c"
    "$SAFETY_CTRL_DIR/src/safety_ctrl_task.c"
)

for combo in "0 0" "1 0" "1 1"; do
    set -- $combo
    rev_d="$1"; rev_e="$2"
    ELF="$OUT_BASE/kdi1_wp1_wp2_revd${rev_d}_reve${rev_e}.elf"
    MAP="$OUT_BASE/kdi1_wp1_wp2_revd${rev_d}_reve${rev_e}.map"
    "$HEAVY" arm-none-eabi-gcc "${WARN_FLAGS[@]}" "${M7_FLAGS[@]}" -O2 \
        -DPLATFORM_TARGET_STM32H7=1 -DSAFETY_CTRL_TARGET_STM32H7=1 -DCAN_INV_TARGET_STM32H7=1 \
        -DBUILD_PROFILE_RELEASE=1 -DKDI1_BOARD_REV_D="$rev_d" -DSAFETY_CTRL_BOARD_REV_D="$rev_d" -DKDI1_BOARD_REV_E="$rev_e" \
        -I"$ROOT_DIR/include" -I"$ROOT_DIR/contracts/include" \
        -I"$SAFETY_CTRL_DIR/include" -I"$SAFETY_CTRL_DIR/src" \
        -I"$CAN_INV_DIR/include" -I"$CAN_INV_DIR/src" \
        -I"$VBAT_DIR/include" -I"$VBAT_DIR/src" \
        "${WP1_M7_SRCS[@]}" "$ROOT_DIR/src/app_init.c" "$ROOT_DIR/src/startup_phase1.c" "$ROOT_DIR/src/wp1_wp2_integration.c" \
        "${WP2_SRCS[@]}" "${WP3_SRCS[@]}" "${WP4_SRCS[@]}" \
        -T"$ROOT_DIR/linker/stm32h723vg.ld" -nostdlib -lgcc \
        -Wl,--gc-sections -Wl,-u,main -Wl,-Map="$MAP" -o "$ELF"
    echo "--- WP1+WP2+WP4 Linked ELF (REV_D=$rev_d, REV_E=$rev_e) ---"
    arm-none-eabi-size "$ELF"
    arm-none-eabi-nm -n "$ELF" | grep -E " (safety_ctrl_init|safety_ctrl_bind_supervision_handle|safety_ctrl_task|vbat_init|drv_adc_init|vbat_bsp_prestart_check|vbat_bsp_pd5_read|can_inv_init|can_inv_bind_supervision_handle|can_inv_task|bsp_fdcan_shutdown)$"
    # WP1-P2-01: Verify .kdi1_supervision_priv exists at 0x20003c00 with size 0x400 in linker map
    if ! python3 -c 'import re,sys; t=open(sys.argv[1]).read(); sys.exit(0 if re.search(r"(?m)^\.kdi1_supervision_priv\s+0x0*20003c00\s+0x400\b", t) else 1)' "$MAP"; then
        echo "FAIL: .kdi1_supervision_priv not at 0x20003c00 size 0x400 in $MAP" >&2
        exit 1
    fi
    echo "Verified .kdi1_supervision_priv @ 0x20003c00 size 0x400 in $MAP"
    # WP3 .kdi1_vbat_state linker-map check (512 B @ 0x20009c00)
    if ! python3 -c 'import re,sys; t=open(sys.argv[1]).read(); sys.exit(0 if re.search(r"(?m)^\.kdi1_vbat_state\s+0x0*20009c00\s+0x200\b", t) else 1)' "$MAP"; then
        echo "FAIL: .kdi1_vbat_state not at 0x20009c00 size 0x200 in $MAP" >&2
        exit 1
    fi
    echo "Verified .kdi1_vbat_state @ 0x20009c00 size 0x200 in $MAP"
    # Systemic Single-Caller Init Gate: every WP init has EXACTLY ONE call site, inside app_init_run
    arm-none-eabi-objdump -d "$ELF" > "$OUT_BASE/elf_disasm.txt"
    python3 - "$OUT_BASE/elf_disasm.txt" << 'INIT_GATE_EOF'
import re, sys
text = open(sys.argv[1]).read()
inits = [
    "safety_ctrl_init", "vbat_init", "drv_adc_init", "can_inv_init",
    "svc_eth_init", "service_port_init", "service_cmds_register_all", "supervision_init"
]
callers = {fn: [] for fn in inits}
cur_fn = None
for line in text.splitlines():
    m_fn = re.match(r"^[0-9a-fA-F]+ <([^>]+)>:", line)
    if m_fn:
        cur_fn = m_fn.group(1)
        continue
    m_bl = re.search(r"\b(?:bl|blx|b\.w)\s+[0-9a-fA-F]+\s+<([^>+]+)>", line)
    if m_bl and m_bl.group(1) in callers:
        callers[m_bl.group(1)].append(cur_fn)
bad = False
for fn, cs in callers.items():
    if len(cs) != 1 or cs[0] != "app_init_run":
        print(f"FAIL [SINGLE-CALLER INIT GATE]: {fn} callers={cs} (expected ['app_init_run'])", file=sys.stderr)
        bad = True
if bad:
    sys.exit(1)
print("PASS [SINGLE-CALLER INIT GATE]: all 8 WP init entry points called exactly once, exclusively from app_init_run.")
INIT_GATE_EOF

    # L-27 §8 (8a, 8b, 8c): M7 ELF SVC stub & R14 privilege-boundary verification
    python3 - "$ELF" "$OUT_BASE/elf_disasm.txt" << 'L27_ELF_EOF'
import re, subprocess, sys

elf, disasm_path = sys.argv[1], sys.argv[2]
nm_out = subprocess.check_output(["arm-none-eabi-nm", "-n", elf], text=True)
syms = {}
for line in nm_out.splitlines():
    parts = line.split()
    if len(parts) >= 3:
        try:
            syms[parts[2]] = (int(parts[0], 16), parts[1])
        except ValueError:
            pass

priv_start = syms["__privileged_functions_start__"][0]
priv_end   = syms["__privileged_functions_end__"][0]
assert priv_start < priv_end, f"Invalid R14 bounds: {hex(priv_start)}..{hex(priv_end)}"

text = open(disasm_path).read()

# (8a) All 21 SVC immediates (0xC0..0xCA, 0xD0..0xD9) emitted at least once
expected_imms = set(list(range(0xC0, 0xCB)) + list(range(0xD0, 0xDA)))
found_imms = set()
svc_total = 0
for m in re.finditer(r"\bsvc\s+(?:0x([0-9a-fA-F]+)|(\d+))", text):
    val = int(m.group(1), 16) if m.group(1) else int(m.group(2), 10)
    svc_total += 1
    if val in expected_imms:
        found_imms.add(val)
missing = sorted(expected_imms - found_imms)
if missing:
    print(f"FAIL [L-27 8a]: missing SVC immediates in {elf}: {[hex(x) for x in missing]}", file=sys.stderr)
    sys.exit(1)

# (8b) No unprivileged-section code branches into [priv_start, priv_end)
cur_addr = None
cur_fn = None
violations = []
for line in text.splitlines():
    m_fn = re.match(r"^([0-9a-fA-F]+)\s+<([^>]+)>:", line)
    if m_fn:
        cur_addr = int(m_fn.group(1), 16)
        cur_fn = m_fn.group(2)
        continue
    if cur_addr is None or (priv_start <= cur_addr < priv_end):
        continue
    m_br = re.search(r"\b(?:bl|blx|b|b\.w|b\.n)\s+([0-9a-fA-F]+)\s+<([^>+]+)>", line)
    if m_br:
        tgt_addr = int(m_br.group(1), 16)
        tgt_fn   = m_br.group(2)
        if priv_start <= tgt_addr < priv_end:
            violations.append(f"{cur_fn}@{hex(cur_addr)} -> {tgt_fn}@{hex(tgt_addr)}")
if violations:
    print(f"FAIL [L-27 8b]: unprivileged -> R14 direct branch(es) in {elf}: {violations}", file=sys.stderr)
    sys.exit(1)

# (8c) Required KDI1_PRIV_FUNC symbols must reside inside R14 [priv_start, priv_end)
must_be_priv = [
    "SVC_Handler", "bsp_svc_trap_dispatch", "bsp_svc_dispatch",
    "bsp_svc_bind", "bsp_svc_bind_gpioe", "bsp_svc_bind_eth_caller",
    "bsp_svc_bind_supervision", "bsp_pins_init", "bsp_clock_init",
    "bsp_mpu_init", "bsp_iwdg_init", "bsp_reset_reason_init", "Reset_Handler"
]
bad_priv = []
for fn in must_be_priv:
    if fn in syms:
        addr = syms[fn][0]
        if not (priv_start <= addr < priv_end):
            bad_priv.append(f"{fn}@{hex(addr)} outside [{hex(priv_start)}, {hex(priv_end)})")
if bad_priv:
    print(f"FAIL [L-27 8c]: privileged symbols outside R14: {bad_priv}", file=sys.stderr)
    sys.exit(1)

print(f"PASS [L-27 8a/8b/8c]: {len(found_imms)}/21 SVC immediates ({svc_total} svc insns), 0 unpriv->R14 branches, all KDI1_PRIV_FUNC inside R14 [{hex(priv_start)}, {hex(priv_end)}).")
L27_ELF_EOF

    # WP1-P2-06: Verify bsp_clock_css_reset_latch_for_test is ABSENT from M7 RELEASE ELF
    if arm-none-eabi-nm "$ELF" | grep -Eq "(_test_|_for_test)"; then
        echo "FAIL: bsp_clock_css_reset_latch_for_test leaked into M7 RELEASE ELF $ELF" >&2
        exit 1
    fi
done

# L-28 (WP2-L6-01): 21 SVC trap stubs, 8 bytes each, in .text.bsp_svc_stubs at 0x08008000..0x080080A8
for _elf in "$OUT_BASE"/kdi1_wp1_wp2_*.elf "$OUT_BASE"/cmake_m7/kdi1_platform_phase2.elf; do
    [ -f "$_elf" ] || continue
    _n=$(arm-none-eabi-nm "$_elf" | grep ' [Tt] bsp_svc_trap_' | grep -vc ' bsp_svc_trap_dispatch$')
    _first=$(arm-none-eabi-nm -n "$_elf" | awk '$3 ~ /^bsp_svc_trap_/ && $3 != "bsp_svc_trap_dispatch" {print $1; exit}')
    _last=$(python3 -c 'import subprocess,sys
best=0
for l in subprocess.check_output(["arm-none-eabi-nm","-nS",sys.argv[1]],text=True).splitlines():
    p=l.split()
    if len(p)>=4 and p[3].startswith("bsp_svc_trap_") and p[3]!="bsp_svc_trap_dispatch":
        best=max(best,int(p[0],16)+int(p[1],16))
print("%x"%best)' "$_elf")
    _ca=$(arm-none-eabi-objdump -d --disassemble=bsp_svc_trap_lv_output_verify "$_elf" | grep -c 'svc[[:space:]]*#\?202')
    if [ "$_n" != "21" ] || [ "$_first" != "08008000" ] || [ "$_last" != "80080a8" ] || [ "$_ca" != "1" ]; then
        echo "FAIL [L-28 stubs]: $_elf stubs=$_n first=$_first end=$_last svc_ca=$_ca (expected 21, 08008000, 80080a8, 1)" >&2
        exit 1
    fi
    echo "PASS [L-28 stubs]: $(basename "$_elf"): 21 stubs 0x$_first..0x0$_last, bsp_svc_trap_lv_output_verify = svc #0xca"
done


# L-27 §8d Negative Test: an unprivileged .text caller directly calling KDI1_PRIV_FUNC bsp_svc_dispatch MUST fail 8b
cat > "$OUT_BASE/bad_unpriv_caller.c" << 'BAD_C_EOF'
#include "bsp_svc.h"
bsp_svc_status_t l27_bad_direct_call(void);
bsp_svc_status_t l27_bad_direct_call(void)
{
    return bsp_svc_dispatch((const void *)0, (uint32_t)BSP_SVC_ID_LV_OUTPUT_SET, 0u);
}
BAD_C_EOF
"$HEAVY" arm-none-eabi-gcc "${M7_FLAGS[@]}" -O2 -std=c11 -nostdlib \
    -T"$ROOT_DIR/linker/stm32h723vg.ld" -Wl,--gc-sections -Wl,-u,l27_bad_direct_call \
    -DBUILD_PROFILE_RELEASE=1 -DPLATFORM_TARGET_STM32H7=1 -DKDI1_BOARD_REV_D=1 -DKDI1_BOARD_REV_E=1 \
    -I"$ROOT_DIR/include" -I"$ROOT_DIR/contracts/include" \
    "$OUT_BASE/bad_unpriv_caller.c" "$OUT_BASE/cmake_m7/CMakeFiles/kdi1_platform_phase2.elf.dir/src/startup_phase1.c.obj" \
    "$OUT_BASE/cmake_m7/libkdi1_platform.a" -lgcc -o "$OUT_BASE/bad_unpriv.elf"
arm-none-eabi-objdump -d "$OUT_BASE/bad_unpriv.elf" > "$OUT_BASE/bad_unpriv.disasm"
if python3 - "$OUT_BASE/bad_unpriv.elf" "$OUT_BASE/bad_unpriv.disasm" << 'NEG_8B_EOF' 2>/dev/null
import re, subprocess, sys
elf, disasm_path = sys.argv[1], sys.argv[2]
syms = {}
for line in subprocess.check_output(["arm-none-eabi-nm", "-n", elf], text=True).splitlines():
    p = line.split()
    if len(p) >= 3:
        try: syms[p[2]] = int(p[0], 16)
        except ValueError: pass
ps, pe = syms["__privileged_functions_start__"], syms["__privileged_functions_end__"]
cur_addr = None
for line in open(disasm_path):
    m = re.match(r"^([0-9a-fA-F]+)\s+<([^>]+)>:", line)
    if m: cur_addr = int(m.group(1), 16); continue
    if cur_addr is None or (ps <= cur_addr < pe): continue
    mb = re.search(r"\b(?:bl|blx|b|b\.w|b\.n)\s+([0-9a-fA-F]+)\s+<([^>+]+)>", line)
    if mb and (ps <= int(mb.group(1), 16) < pe):
        sys.exit(1)
sys.exit(0)
NEG_8B_EOF
then
    echo "FAIL [L-27 8d]: negative unprivileged->R14 branch check unexpectedly passed!" >&2
    exit 1
fi
echo "PASS [L-27 8d]: negative test confirmed unprivileged direct call to bsp_svc_dispatch is caught and rejected."

bash "$CI_GATE" --wp platform --root "$ROOT_DIR" \
    --allowlist "$ALLOWLIST" \
    --deviations "$DEVIATIONS_MD" \
    --dev-prefix DEV-1 \
    --coverage-dir "$OUT_BASE/cov_revd0_reve0" \
    --coverage-dir "$OUT_BASE/cov_revd1_reve0" \
    --coverage-dir "$OUT_BASE/cov_revd1_reve1" \
    --cppcheck-report "$CPP_LOG" \
    || exit 1

echo "ALL WP1 PHASE 2 GATES PASSED."
