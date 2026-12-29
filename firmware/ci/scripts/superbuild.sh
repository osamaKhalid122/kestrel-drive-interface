#!/usr/bin/env bash
# Kestrel Drive Interface (KDI-1) - WP8 top-level superbuild driver.
# Builds cmake/ for host and Cortex-M7, REV_D 0 and 1, RELEASE profile, then writes
# a stack-usage summary (from *.su) and collects linker .map files into ci/out/super/reports.
# Heavy builds run under ../../tools/heavy.sh, or the verified bundled ci/scripts/heavy.sh
# when that is absent (re-entrant via KDI1_HEAVY_LOCK_HELD).
# Exit non-zero if any configure/build fails.
set -uo pipefail
CI_DIR="$(cd -P -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd -P)" || exit 1
KDI1_DIR="$(cd -P -- "${CI_DIR}/.." && pwd -P)" || exit 1
OUT="${KDI1_CI_OUT:-${CI_DIR}/out}"
SUP="${OUT}/super"
REP="${SUP}/reports"
if [[ ! -f "${CI_DIR}/scripts/kdi1_heavy_select.sh" ]]; then
  echo "FAIL superbuild: shared heavy-job selector ci/scripts/kdi1_heavy_select.sh missing" >&2
  exit 1
fi
if ! heavy_sel="$(bash "${CI_DIR}/scripts/kdi1_heavy_select.sh" "${KDI1_DIR}" "${CI_DIR}")"; then
  echo "FAIL superbuild: ${heavy_sel#* }" >&2
  exit 1
fi
HEAVY="${heavy_sel#* }"
mkdir -p "${REP}"
rm -rf "${SUP:?}"/{host,m7}_[01] "${REP:?}"/*
rc_all=0
run_one() { # run_one <tag> <rev> [toolchain]
  local tag="$1" rev="$2" tc="${3:-}" b="${SUP}/$1" rc=0
  local args=(-S "${CI_DIR}/cmake" -B "${b}" -G Ninja "-DKDI1_BOARD_REV_D=${rev}" -DKDI1_BUILD_PROFILE=RELEASE)
  if [[ -n "${tc}" ]]; then args+=("-DCMAKE_TOOLCHAIN_FILE=${tc}" -DPLATFORM_TARGET_STM32H7=ON); fi
  {
    cmake "${args[@]}" && "${HEAVY}" cmake --build "${b}"
  } > "${OUT}/super_${tag}.log" 2>&1 || rc=$?
  if [[ "${rc}" -eq 0 ]]; then
    echo "PASS superbuild ${tag}"
  else
    echo "FAIL superbuild ${tag} (exit ${rc}), see out/super_${tag}.log"
    rc_all=1
  fi
}
for rev in 0 1; do
  run_one "host_${rev}" "${rev}"
  run_one "m7_${rev}" "${rev}" "${CI_DIR}/cmake/arm-none-eabi-m7.cmake"
done

# Stack-usage summary: one line per function, sorted by bytes descending.
for b in "${SUP}"/{host,m7}_[01]; do
  [[ -d "${b}" ]] || continue
  tag="$(basename "${b}")"
  {
    echo "# stack usage ${tag}: bytes function qualifiers (source:file:line)"
    find "${b}" -name '*.su' -print0 | xargs -0 -r cat | awk -F'\t' '{ printf "%6d  %s  %s\n", $2, $3, $1 }' | sort -k1,1nr
  } > "${REP}/stack_${tag}.txt"
  n="$(find "${b}" -name '*.su' | wc -l)"
  echo "stack report ${tag}: ${n} .su file(s)"
  find "${b}" -name '*.map' -print0 | while IFS= read -r -d '' m; do
    cp -p "${m}" "${REP}/map_${tag}_$(basename "${m}")"
  done
  echo "map report ${tag}: $(find "${REP}" -name "map_${tag}_*" | wc -l) .map file(s)"
done
# Strip absolute path prefixes from logs and reports (naming sweep hygiene).
# Logical path as invoked (keeps a symlinked prefix), plus the physical path.
FW_LOGICAL="$(cd -L -- "$(dirname -- "${BASH_SOURCE[0]}")/../../../.." && pwd -L)"
FW_DIR="$(cd -P -- "${KDI1_DIR}/../.." && pwd -P)"
find "${OUT}" -maxdepth 1 -name 'super_*.log' -exec sed -i -e "s|${FW_LOGICAL}/||g" -e "s|${FW_DIR}/||g" -e "s|$(readlink -f "${FW_DIR}")/||g" {} +
find "${REP}" -type f -exec sed -i -e "s|${FW_LOGICAL}/||g" -e "s|${FW_DIR}/||g" -e "s|$(readlink -f "${FW_DIR}")/||g" {} +
exit "${rc_all}"
