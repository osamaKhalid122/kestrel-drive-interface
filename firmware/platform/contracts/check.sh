#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
INC_DIR="${SCRIPT_DIR}/include"
STUB_DIR="${SCRIPT_DIR}/stubs"
TMP_DIR="$(mktemp -d)"
trap 'rm -rf "${TMP_DIR}"' EXIT

WARN_FLAGS=(
    -Wall -Wextra -Werror -Wpedantic
    -Wconversion -Wsign-conversion -Wshadow -Wcast-qual -Wstrict-prototypes
)

ALLOW_SKIP=0
for arg in "$@"; do
    case "${arg}" in
        --allow-skip)
            ALLOW_SKIP=1
            ;;
        *)
            echo "[check] ERROR: unknown option '${arg}' (supported: --allow-skip)" >&2
            exit 2
            ;;
    esac
done

PASS_COUNT=0
SKIP_COUNT=0

# 1. Host gcc: C99 and C11 standalone header self-containment + stubs
for std in c99 c11; do
    echo "[check] Host gcc (-std=${std}): header self-containment"
    for hdr in "${INC_DIR}"/*.h; do
        base="$(basename "${hdr}")"
        printf '#include "%s"\nint main(void) { return 0; }\n' "${base}" > "${TMP_DIR}/hdr_${std}_${base}.c"
        gcc "-std=${std}" "${WARN_FLAGS[@]}" -I"${INC_DIR}" -fsyntax-only "${TMP_DIR}/hdr_${std}_${base}.c"
    done
    PASS_COUNT=$((PASS_COUNT + 1))

    echo "[check] Host gcc (-std=${std}): compiling all stubs"
    for src in "${STUB_DIR}"/*.c; do
        base="$(basename "${src}" .c)"
        gcc "-std=${std}" "${WARN_FLAGS[@]}" -I"${INC_DIR}" -I"${STUB_DIR}" -c "${src}" -o "${TMP_DIR}/${std}_${base}.o"
    done
    PASS_COUNT=$((PASS_COUNT + 1))
done

# 2. Host gcc (C11): linked smoke test exercising v1.1 contract rules
echo "[check] Host gcc (-std=c11): linking & running smoke test"
cat > "${TMP_DIR}/smoke.c" <<'EOF'
#include "contract_stubs.h"
int main(void)
{
    vbat_telemetry_snapshot_t vbat;
    can_inv_snapshot_t can_s;
    eth_snapshot_t eth_s;
    service_session_status_t svc_s;
    supervision_verdict_t verd;
    telemetry_snapshot_t tel;
    supervision_handle_t h;
    osal_task_handle_t t_can;
    osal_task_handle_t t_qm;
    uint32_t dummy_a = 1u;
    uint32_t dummy_b = 2u;
    int32_t eep_val = 0;
    uint8_t dummy_payload[4] = { 1u, 2u, 3u, 4u };

    osal_stub_reset();
    vbat_telemetry_stub_reset();
    can_inv_stub_reset();
    eth_stub_reset();
    service_port_stub_reset();
    supervision_stub_reset();
    telemetry_stub_reset();

    if (vbat_telemetry_get(&vbat) != VBAT_TEL_OK) { return 1; }
    if (can_inv_get_snapshot(&can_s) != CAN_INV_OK) { return 2; }
    if (eth_if_get_snapshot(&eth_s) != ETH_IF_OK) { return 3; }
    if (service_port_get_session_status(&svc_s) != SERVICE_PORT_OK) { return 4; }
    if (supervision_get_latest_verdict(&verd) != SUPERVISION_OK) { return 5; }
    if (verd.pass_enc != SUPERVISION_PASS_ENC_FALSE) { return 6; }
    if (telemetry_if_get_snapshot(&tel) != TELEMETRY_OK) { return 7; }

    /* KC-02: set_cal rejected when LV is ON */
    vbat_telemetry_stub_set_safety_state(TELEMETRY_SAFETY_STATE_LV_ON);
    if (vbat_telemetry_set_cal(1000000u, true) != VBAT_TEL_ERR_LV_NOT_OFF) { return 8; }
    vbat_telemetry_stub_set_safety_state(TELEMETRY_SAFETY_STATE_SAFE_OFF);
    if (vbat_telemetry_set_cal(1000000u, true) != VBAT_TEL_OK) { return 9; }

    /* KC-04 / CD-04: EEPROM timeout cap & set unsupported */
    if (can_inv_eeprom_get(1u, &eep_val, CAN_INV_EEPROM_MAX_TIMEOUT_MS + 1u) != CAN_INV_ERR_PARAM) { return 10; }
    if (can_inv_eeprom_set(1u, 42, 10u) != CAN_INV_ERR_UNSUPPORTED) { return 11; }

    /* KC-06 / KC-11 / KC-12a: split check-in, osal_task_current() mismatch & post-scheduler seal */
    t_can.impl = (void *)&dummy_a;
    t_qm.impl = (void *)&dummy_b;
    if (osal_scheduler_started()) { return 12; }
    if (supervision_register_safety_task(SUPERVISION_SAFETY_TASK_CAN_INV, t_can, &h) != SUPERVISION_OK) { return 13; }
    /* Duplicate registration on bound slot returns UNAUTHORIZED (KC-12a) */
    if (supervision_register_safety_task(SUPERVISION_SAFETY_TASK_CAN_INV, t_can, &h) != SUPERVISION_ERR_UNAUTHORIZED) { return 14; }
    /* Post-scheduler registration on unbound slot returns UNAUTHORIZED (KC-12a) */
    osal_stub_set_scheduler_started(true);
    if (!osal_scheduler_started()) { return 15; }
    if (supervision_register_safety_task(SUPERVISION_SAFETY_TASK_MONITOR, t_qm, &h) != SUPERVISION_ERR_UNAUTHORIZED) { return 16; }
    /* Caller mismatch via osal_task_current() returns UNAUTHORIZED (KC-11) */
    osal_stub_set_current_task(t_qm);
    if (osal_task_current().impl != t_qm.impl) { return 20; }
    if (supervision_checkin_safety(h, 1u, 10u) != SUPERVISION_ERR_UNAUTHORIZED) { return 21; }
    osal_stub_set_current_task(t_can);
    if (supervision_checkin_safety(h, 1u, 10u) != SUPERVISION_OK) { return 22; }
    if (supervision_checkin_qm(SUPERVISION_QM_TASK_SERVICE, 1u, 10u) != SUPERVISION_OK) { return 23; }
    /* KC-12b: wrap-safe freshness boundary check (<= 150 fresh, > 150 fail) */
    if ((uint32_t)(50u - 0xFFFFFF9Cu) != 150u) { return 24; }
    if (!((uint32_t)(50u - 0xFFFFFF9Cu) <= SUPERVISION_VERDICT_MAX_AGE_MS)) { return 25; }
    if ((uint32_t)(51u - 0xFFFFFF9Cu) <= SUPERVISION_VERDICT_MAX_AGE_MS) { return 26; }

    /* KC-09: session_timeout_ms == 0 rejected; ETH payload cap */
    if (service_port_init(0u) != SERVICE_PORT_ERR_PARAM) { return 17; }
    if (eth_if_publish_telemetry(dummy_payload, ETH_IF_MAX_PAYLOAD + 1u) != ETH_IF_ERR_PARAM) { return 18; }
    if (eth_if_publish_telemetry(dummy_payload, 4u) != ETH_IF_ERR_UNSUPPORTED) { return 19; }
    return 0;
}
EOF
gcc -std=c11 "${WARN_FLAGS[@]}" -I"${INC_DIR}" -I"${STUB_DIR}" "${TMP_DIR}/smoke.c" "${TMP_DIR}"/c11_*.o -o "${TMP_DIR}/smoke"
"${TMP_DIR}/smoke"
PASS_COUNT=$((PASS_COUNT + 1))

# 3. WP2 include-order check in both orders (+ KC-10 _Static_assert verification)
WP2_INC="${KDI1_WP2_INC_DIR:-}"
if [[ -z "${WP2_INC}" ]]; then
    for cand in "${SCRIPT_DIR}/../safety_ctrl/include" "${SCRIPT_DIR}/../../kdi1-verify/safety_ctrl/include" "${SCRIPT_DIR}/../../../engineer/kdi1/safety_ctrl/include"; do
        if [[ -f "${cand}/safety_ctrl.h" ]]; then
            WP2_INC="${cand}"
            break
        fi
    done
fi

if [[ -n "${WP2_INC}" ]]; then
    echo "[check] WP2 include-order check (both orders, C11)"
    cat > "${TMP_DIR}/order_a.c" <<'EOF'
#include "safety_ctrl.h"
#include "vbat_if.h"
#include "inverter_if.h"
#include "telemetry_if.h"
int main(void) { return 0; }
EOF
    cat > "${TMP_DIR}/order_b.c" <<'EOF'
#include "telemetry_if.h"
#include "safety_ctrl.h"
#include "vbat_if.h"
#include "inverter_if.h"
int main(void) { return 0; }
EOF
    gcc -std=c11 "${WARN_FLAGS[@]}" -DBUILD_PROFILE_RELEASE -I"${INC_DIR}" -I"${WP2_INC}" -fsyntax-only "${TMP_DIR}/order_a.c"
    gcc -std=c11 "${WARN_FLAGS[@]}" -DBUILD_PROFILE_RELEASE -I"${INC_DIR}" -I"${WP2_INC}" -fsyntax-only "${TMP_DIR}/order_b.c"
    PASS_COUNT=$((PASS_COUNT + 1))
else
    echo "[check] SKIP: WP2 safety_ctrl/include not found (set KDI1_WP2_INC_DIR to enable)"
    SKIP_COUNT=$((SKIP_COUNT + 1))
fi

# 4. Cortex-M7 standalone header + stub compile check
if command -v arm-none-eabi-gcc >/dev/null 2>&1; then
    M7_FLAGS=(-mcpu=cortex-m7 -mfpu=fpv5-d16 -mfloat-abi=hard -mthumb -O2)
    for std in c99 c11; do
        echo "[check] arm-none-eabi-gcc (-std=${std}, Cortex-M7): standalone headers & stubs"
        for hdr in "${INC_DIR}"/*.h; do
            base="$(basename "${hdr}")"
            arm-none-eabi-gcc "${M7_FLAGS[@]}" "-std=${std}" "${WARN_FLAGS[@]}" -I"${INC_DIR}" -fsyntax-only "${TMP_DIR}/hdr_${std}_${base}.c"
        done
        for src in "${STUB_DIR}"/*.c; do
            base="$(basename "${src}" .c)"
            arm-none-eabi-gcc "${M7_FLAGS[@]}" "-std=${std}" "${WARN_FLAGS[@]}" -I"${INC_DIR}" -I"${STUB_DIR}" -c "${src}" -o "${TMP_DIR}/m7_${std}_${base}.o"
        done
        PASS_COUNT=$((PASS_COUNT + 1))
    done
else
    echo "[check] SKIP: arm-none-eabi-gcc not installed"
    SKIP_COUNT=$((SKIP_COUNT + 1))
fi

# 5. clang-tidy (cert-*, bugprone-*)
if command -v clang-tidy >/dev/null 2>&1; then
    echo "[check] clang-tidy (cert-*,bugprone-*) on headers and stubs"
    cat > "${TMP_DIR}/all_headers.c" <<'EOF'
#include "telemetry_if.h"
int main(void) { return 0; }
EOF
    clang-tidy --quiet --checks='-*,cert-*,bugprone-*' --warnings-as-errors='*'         --header-filter="${INC_DIR}/.*"         "${TMP_DIR}/all_headers.c" -- -std=c11 -I"${INC_DIR}" >/dev/null 2>&1 ||         clang-tidy --checks='-*,cert-*,bugprone-*' --warnings-as-errors='*'         --header-filter="${INC_DIR}/.*"         "${TMP_DIR}/all_headers.c" -- -std=c11 -I"${INC_DIR}"
    clang-tidy --quiet --checks='-*,cert-*,bugprone-*,-bugprone-easily-swappable-parameters' --warnings-as-errors='*'         --header-filter="${INC_DIR}/.*"         "${STUB_DIR}"/*.c -- -std=c11 -I"${INC_DIR}" -I"${STUB_DIR}" >/dev/null 2>&1 ||         clang-tidy --checks='-*,cert-*,bugprone-*,-bugprone-easily-swappable-parameters' --warnings-as-errors='*'         --header-filter="${INC_DIR}/.*"         "${STUB_DIR}"/*.c -- -std=c11 -I"${INC_DIR}" -I"${STUB_DIR}"
    PASS_COUNT=$((PASS_COUNT + 1))
else
    echo "[check] SKIP: clang-tidy not installed"
    SKIP_COUNT=$((SKIP_COUNT + 1))
fi

# 6. cppcheck with MISRA addon
MISRA_PY=""
for cand in /usr/lib/x86_64-linux-gnu/cppcheck/addons/misra.py /usr/share/cppcheck/addons/misra.py /usr/lib/cppcheck/addons/misra.py; do
    if [[ -f "${cand}" ]]; then
        MISRA_PY="${cand}"
        break
    fi
done

if command -v cppcheck >/dev/null 2>&1 && [[ -n "${MISRA_PY}" ]]; then
    echo "[check] cppcheck + MISRA addon (headers)"
    cat > "${TMP_DIR}/misra_headers.c" <<'EOF'
#include "telemetry_if.h"
int main(void) { return 0; }
EOF
    cppcheck --quiet --std=c11 --enable=warning,style,performance,portability         --addon="${MISRA_PY}" --inline-suppr         --error-exitcode=1         --suppress=missingIncludeSystem         --suppress=misra-c2012-2.5         -I"${INC_DIR}" "${TMP_DIR}/misra_headers.c"
    PASS_COUNT=$((PASS_COUNT + 1))
else
    echo "[check] SKIP: cppcheck or MISRA addon not installed"
    SKIP_COUNT=$((SKIP_COUNT + 1))
fi

echo "[check] SUMMARY: PASS=${PASS_COUNT} SKIP=${SKIP_COUNT}"
if [[ "${SKIP_COUNT}" -gt 0 ]]; then
    if [[ "${ALLOW_SKIP}" -eq 1 ]]; then
        echo "[check] WARN: allowing SKIP=${SKIP_COUNT} because --allow-skip was passed (local-only; forbidden in CI)"
    else
        echo "[check] FAIL: SKIP=${SKIP_COUNT} > 0 (pass --allow-skip for local-only runs; CI must never pass --allow-skip)" >&2
        exit 1
    fi
fi
