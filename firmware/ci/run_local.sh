#!/usr/bin/env bash
# Kestrel Drive Interface (KDI-1) - WP8 local CI runner (no Docker needed).
#
# Runs the same gates the GitHub Actions workflow runs:
#   1. frozen contract check (contracts/check.sh)
#   2. every discovered WP's scripts/build_host.sh
#   3. every discovered WP's CMake build (host, plus Cortex-M7 if the WP has a toolchain file)
#   4. independent coverage re-check: 100% line, branch and MCDC per REV_D variant
#   5. FR-12 allowlist format check (DEV-ID | file | rule | line, fixed-string keys)
#   6. naming-hygiene rg sweep (must return 0 hits)
#
# WP trees and the contract pack are only READ. Each WP is copied into
# ci/out/work/kdi1/<wp>/ and built there, because the WP scripts write and
# delete <wp>/out_host inside their own tree. All output stays under ci/out/.
#
# Usage: run_local.sh [--contracts-only|--skip-contracts] [wp ...]
#   default WP set: every <kdi1>/<wp>/scripts/build_host.sh except ci/.
#   FR-12 strict (line/symbol key required) applies to every WP.
# Exit status: 0 = all gates passed, 1 = at least one gate failed, 2 = usage/setup error.
set -euo pipefail

CI_DIR="$(cd -P -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd -P)"
# KDI1_TREE_ROOT overrides the WP root (used only by WP8 self-tests with fixture trees).
KDI1_DIR="$(cd -P -- "${KDI1_TREE_ROOT:-${CI_DIR}/..}" && pwd -P)"
FW_DIR="$(cd -P -- "${KDI1_DIR}/../.." && pwd -P)"
OUT="${KDI1_CI_OUT:-${CI_DIR}/out}"
WORK="${OUT}/work"
LOGS="${OUT}/logs"
SUMMARY="${OUT}/summary.txt"
# Shared heavy-job wrapper. Prefer ../tools/heavy.sh when the checkout has it.
# A clean GitHub Actions checkout has no firmware/tools/, so fall back to the
# bundled copy ci/scripts/heavy.sh. scripts/kdi1_heavy_select.sh is shared with
# scripts/superbuild.sh and checks the bundled copy's pinned sha256 and exec bit.
HEAVY=""
HEAVY_FROM_BUNDLE=0
HEAVY_ERROR="shared heavy-job selector ci/scripts/kdi1_heavy_select.sh missing"
if [[ -f "${CI_DIR}/scripts/kdi1_heavy_select.sh" ]]; then
  heavy_rc=0
  heavy_sel="$(bash "${CI_DIR}/scripts/kdi1_heavy_select.sh" "${KDI1_DIR}" "${CI_DIR}")" || heavy_rc=$?
  case "${heavy_sel%% *}" in
    shared|bundle)
      if [[ "${heavy_rc}" -eq 0 ]]; then HEAVY="${heavy_sel#* }"; fi
      if [[ "${heavy_sel%% *}" == "bundle" ]]; then HEAVY_FROM_BUNDLE=1; fi
      ;;
    bundle-error)
      HEAVY_FROM_BUNDLE=1
      HEAVY_ERROR="${heavy_sel#* }"
      ;;
    none) HEAVY_ERROR="${heavy_sel#* }" ;;
    *) HEAVY_ERROR="shared heavy-job selector failed (exit ${heavy_rc})" ;;
  esac
fi
PLATFORM_TMP_OUT="${TMPDIR:-$(dirname "$(mktemp -u)")}/kdi1_wp1_out"
MISRA_ADDON="/usr/lib/x86_64-linux-gnu/cppcheck/addons/misra.py"

CONTRACTS_ONLY=0
SKIP_CONTRACTS=0
WP_ARGS=()
for a in "$@"; do
  case "${a}" in
    --contracts-only) CONTRACTS_ONLY=1 ;;
    --skip-contracts) SKIP_CONTRACTS=1 ;;
    -h|--help) sed -n '2,20p' "${BASH_SOURCE[0]}"; exit 0 ;;
    -*) echo "unknown option: ${a}" >&2; exit 2 ;;
    *) WP_ARGS+=("${a}") ;;
  esac
done

# Locate the frozen contract pack (read-only input).
CONTRACTS=""
for c in "${KDI1_DIR}/contracts" "${FW_DIR}/lead/kdi1/contracts" "${KDI1_DIR}/../firmware/contracts"; do
  if [[ -f "${c}/check.sh" ]]; then CONTRACTS="$(cd -P -- "${c}" && pwd -P)"; break; fi
done

WP2_INC_DIR="${KDI1_DIR}/safety_ctrl/include"
if [[ ! -f "${WP2_INC_DIR}/safety_ctrl.h" ]]; then WP2_INC_DIR="$(cd -P -- "${CI_DIR}/.." && pwd -P)/safety_ctrl/include"; fi

FAILS=0
NOTES=0
: > /dev/null
mkdir -p "${OUT}"
rm -rf "${WORK}" "${LOGS}" "${OUT}/cmake" "${OUT}/mcdc" "${OUT}/tmp"
mkdir -p "${OUT}/tmp"
mkdir -p "${WORK}/kdi1/tools" "${LOGS}"
: > "${SUMMARY}"

record() { # record <PASS|FAIL|NOTE> <gate> <detail>
  printf '%-4s | %-28s | %s\n' "$1" "$2" "$3" | tee -a "${SUMMARY}"
  if [[ "$1" == "FAIL" ]]; then FAILS=$((FAILS + 1)); fi
  if [[ "$1" == "NOTE" ]]; then NOTES=$((NOTES + 1)); fi
}

# Remove absolute path prefixes from logs kept under ci/out (naming sweep hygiene).
sanitize_logs() {
  find "${OUT}" -type f \( -name '*.log' -o -name 'summary.txt' -o -name '*.sha256' -o -name '*.su' -o -name '*.map' -o -name '*.gcov' \) \
    -exec sed -i -e "s|${FW_DIR}/||g" -e "s|$(readlink -f "${FW_DIR}")/||g" {} +
}

# ---------------------------------------------------------------- tools
echo "=== Tool versions ===" | tee -a "${SUMMARY}"
for t in arm-none-eabi-gcc gcc cppcheck clang-tidy gcovr cmake ninja rg flock python3; do
  if ! command -v "${t}" >/dev/null 2>&1; then
    record FAIL tools "${t} not installed"
  fi
done
{
  arm-none-eabi-gcc --version | head -n1
  gcc --version | head -n1
  cppcheck --version
  clang-tidy --version | grep -F 'version'
  gcovr --version | head -n1
  cmake --version | head -n1
  printf 'ninja %s\n' "$(ninja --version)"
  rg --version | head -n1
  flock --version
} 2>&1 | tee -a "${SUMMARY}" || record FAIL tools "version query failed"
# WP8-07: exact pinned tool versions are enforced; any mismatch fails the run.
check_ver() { # check_ver <tool> <expected> <actual>
  if [[ "$3" == "$2" ]]; then
    record PASS "tool version $1" "$3"
  else
    record FAIL "tool version $1" "expected $2, got '${3:-none}'"
  fi
}
# The compiler version is the last field group of the first --version line
# ("... (15:14.2.rel1-1) 14.2.1 20241119"); the Debian package field is ignored.
ver_of() { "$@" 2>/dev/null | head -n1 | grep -Eo '[0-9]+\.[0-9]+(\.[0-9]+)?' | tail -n1; }
check_ver arm-none-eabi-gcc 14.2.1 "$(ver_of arm-none-eabi-gcc --version)"
check_ver gcc 14.2.0 "$(ver_of gcc --version)"
check_ver cppcheck 2.17.1 "$(ver_of cppcheck --version)"
check_ver clang-tidy 19.1.7 "$(clang-tidy --version 2>/dev/null | sed -n 's/.*version \([0-9.]*\).*/\1/p' | head -n1)"
check_ver gcovr 7.2 "$(ver_of gcovr --version)"
check_ver cmake 3.31.6 "$(ver_of cmake --version)"
check_ver ninja 1.12.1 "$(ninja --version 2>/dev/null | head -n1)"
if [[ ! -f "${MISRA_ADDON}" ]]; then record FAIL tools "cppcheck MISRA addon missing: misra.py"; fi
if [[ -z "${HEAVY}" || ! -f "${HEAVY}" ]]; then
  record FAIL tools "${HEAVY_ERROR}"
elif [[ "${HEAVY_FROM_BUNDLE}" -eq 1 ]]; then
  record NOTE tools "../tools/heavy.sh absent; using bundled ci/scripts/heavy.sh"
fi
# ---------------------------------------------------------------- pinned WP list
# ci/wp_list.txt is the canonical WP list (Lead ruling, AC-W8-01). Its sha256 is pinned
# here so a tampered list fails (N10). ci is tooling, not a WP.
WP_LIST="${CI_DIR}/wp_list.txt"
WP_LIST_SHA256="89af873744f9827f89a540dd012fd85b4672561dc8c1faf929945ea0c090a1db"
KNOWN_WPS=()
if [[ ! -f "${WP_LIST}" ]]; then
  record FAIL "WP list" "ci/wp_list.txt missing"
elif [[ "$(sha256sum "${WP_LIST}" | cut -d' ' -f1)" != "${WP_LIST_SHA256}" ]]; then
  record FAIL "WP list" "ci/wp_list.txt differs from its pinned sha256 (tampered or changed without re-pin)"
else
  while IFS= read -r line; do
    line="${line%%#*}"; line="${line//[[:space:]]/}"
    [[ -n "${line}" ]] && KNOWN_WPS+=("${line}")
  done < "${WP_LIST}"
  record PASS "WP list" "ci/wp_list.txt matches pinned sha256: ${KNOWN_WPS[*]}"
fi
in_list() { local k; for k in "${KNOWN_WPS[@]}"; do [[ "$1" == "${k}" ]] && return 0; done; return 1; }

# ---------------------------------------------------------------- discover
WPS=()
ABSENT_WPS=()
if [[ "${#KNOWN_WPS[@]}" -gt 0 && "${CONTRACTS_ONLY}" -eq 0 ]]; then
  if [[ "${#WP_ARGS[@]}" -gt 0 ]]; then
    for wp in "${WP_ARGS[@]}"; do
      if ! in_list "${wp}"; then
        record FAIL "WP selection" "'${wp}' is not on ci/wp_list.txt"
      elif [[ ! -d "${KDI1_DIR}/${wp}" ]]; then
        ABSENT_WPS+=("${wp}")
      else
        WPS+=("${wp}")
      fi
    done
  else
    for wp in "${KNOWN_WPS[@]}"; do
      if [[ ! -d "${KDI1_DIR}/${wp}" ]]; then ABSENT_WPS+=("${wp}"); else WPS+=("${wp}"); fi
    done
  fi
  # Any directory carrying a WP gate but not on the list is a FAIL.
  for d in "${KDI1_DIR}"/*/; do
    name="$(basename "${d}")"
    if [[ -f "${d}/scripts/build_host.sh" && "${name}" != "ci" ]] && ! in_list "${name}"; then
      record FAIL "WP discovery" "directory '${name}' has scripts/build_host.sh but is not on ci/wp_list.txt"
    fi
  done
fi
echo "=== Work packages: ${WPS[*]} ===" | tee -a "${SUMMARY}"
if [[ "${CONTRACTS_ONLY}" -eq 0 && "${#KNOWN_WPS[@]}" -gt 0 ]]; then
  if [[ "${#ABSENT_WPS[@]}" -gt 0 ]]; then
    record NOTE "WP discovery" "ABSENT (not present on this branch): ${ABSENT_WPS[*]}"
  else
    record PASS "WP discovery" "no listed WP absent"
  fi
  if [[ "${#WPS[@]}" -eq 0 ]]; then record FAIL "WP discovery" "no WP to test"; fi
fi

# ---------------------------------------------------------------- snapshot sources (read-only proof)
snapshot() {
  local d
  for d in "$@"; do
    # Generated build output (out_host/, out/, cppcheck dumps) is excluded: other WP
    # workers create and delete it while CI runs, and it is not source.
    ( cd "${KDI1_DIR}" && find "${d}" \( -name out_host -o -name out -o -name build \) -prune -o -type f ! -name '*.dump' -print0 | sort -z | xargs -0 -r sha256sum )
  done
}
SNAP_DIRS=()
for wp in "${WPS[@]}"; do SNAP_DIRS+=("${wp}"); done
if [[ "${#SNAP_DIRS[@]}" -gt 0 ]]; then snapshot "${SNAP_DIRS[@]}" > "${OUT}/src_before.sha256"; fi
if [[ -n "${CONTRACTS}" ]]; then
  ( cd "${CONTRACTS}" && find . -type f -print0 | sort -z | xargs -0 sha256sum ) > "${OUT}/contracts_before.sha256"
fi

# ---------------------------------------------------------------- stage copies
# Stage the selected wrapper next to the staged WPs so each WP build_host.sh
# finds ../tools/heavy.sh even when the checkout has no tools/ directory.
# The staged copy is under ci/out, so the checkout is not modified.
if [[ -n "${HEAVY}" && -f "${HEAVY}" ]]; then
  cp -p "${HEAVY}" "${WORK}/kdi1/tools/heavy.sh"
  chmod u+x "${WORK}/kdi1/tools/heavy.sh"
  if [[ "${HEAVY_FROM_BUNDLE}" -eq 1 ]]; then
    HEAVY="${WORK}/kdi1/tools/heavy.sh"
  fi
else
  record FAIL tools "cannot stage heavy.sh: wrapper not found"
fi
# Every WP build_host.sh locates the shared gate at <wp>/../ci/scripts/kdi1_wp_gate.sh,
# so stage a copy of ci/ (without generated out/) next to the staged WPs.
mkdir -p "${WORK}/kdi1/ci"
tar -C "${CI_DIR}" --exclude=./out -cf - . | tar -C "${WORK}/kdi1/ci" -xf -
for wp in "${WPS[@]}"; do
  if [[ ! -f "${KDI1_DIR}/${wp}/scripts/build_host.sh" ]]; then
    record FAIL "${wp}" "no scripts/build_host.sh"
    continue
  fi
  mkdir -p "${WORK}/kdi1/${wp}"
  # copy sources only; skip any stale in-tree build output
  # Copy, then confirm the source did not change mid-copy (parallel WP worker writing).
  # Retry up to 3 times; a copy that never settles fails the WP.
  stable=0
  for _attempt in 1 2 3; do
    rm -rf "${WORK:?}/kdi1/${wp}"
    mkdir -p "${WORK}/kdi1/${wp}"
    snapshot "${wp}" > "${OUT}/copy_${wp}_before.sha256"
    tar -C "${KDI1_DIR}/${wp}" --exclude=./out_host --exclude=./build --exclude='./build_*' -cf - . \
      | tar -C "${WORK}/kdi1/${wp}" -xf -
    snapshot "${wp}" > "${OUT}/copy_${wp}_after.sha256"
    if cmp -s "${OUT}/copy_${wp}_before.sha256" "${OUT}/copy_${wp}_after.sha256"; then stable=1; break; fi
  done
  if [[ "${stable}" -eq 0 ]]; then
    record FAIL "${wp} staging" "source tree kept changing during copy (3 attempts)"
  fi
  chmod -R u+w "${WORK}/kdi1/${wp}"
done
# WP1 phase 2 links WP2 sources from ../safety_ctrl; stage a read-only copy when
# platform is built without safety_ctrl in the WP list.
if [[ -d "${WORK}/kdi1/platform" && ! -d "${WORK}/kdi1/safety_ctrl" && -d "${KDI1_DIR}/safety_ctrl" ]]; then
  mkdir -p "${WORK}/kdi1/safety_ctrl"
  tar -C "${KDI1_DIR}/safety_ctrl" --exclude=./out_host -cf - . | tar -C "${WORK}/kdi1/safety_ctrl" -xf -
fi
# WP1 phase 2 also compiles WP3 and WP4 sources from ../vbat and ../can_inv.
# A single-WP matrix job stages only platform, so stage those siblings too.
if [[ -d "${WORK}/kdi1/platform" ]]; then
  for sib in vbat can_inv; do
    if [[ ! -d "${WORK}/kdi1/${sib}" && -d "${KDI1_DIR}/${sib}" ]]; then
      mkdir -p "${WORK}/kdi1/${sib}"
      tar -C "${KDI1_DIR}/${sib}" --exclude=./out_host -cf - . | tar -C "${WORK}/kdi1/${sib}" -xf -
    fi
  done
fi
# WP2 resolves the vendored FreeRTOS kernel at ../platform/third_party/freertos.
# Stage a read-only copy when safety_ctrl is built without platform in the WP list,
# otherwise scripts/build_host.sh exits before writing cppcheck reports.
if [[ -d "${WORK}/kdi1/safety_ctrl" && ! -d "${WORK}/kdi1/platform" && -d "${KDI1_DIR}/platform" ]]; then
  mkdir -p "${WORK}/kdi1/platform"
  tar -C "${KDI1_DIR}/platform" --exclude=./out_host -cf - . | tar -C "${WORK}/kdi1/platform" -xf -
fi

# ---------------------------------------------------------------- contracts
if [[ "${SKIP_CONTRACTS}" -eq 1 ]]; then
  record NOTE contracts "skipped (--skip-contracts; run in the contracts job)"
elif [[ -z "${CONTRACTS}" ]]; then
  record FAIL contracts "contracts/check.sh not found"
else
  # Run the Lead's check.sh in place (read-only); its mktemp dir goes to ci/out/tmp.
  rc=0
  # KC-13: never pass --allow-skip; any SKIP>0 fails even if check.sh exits 0.
  ( cd "${CONTRACTS}" && TMPDIR="${OUT}/tmp" KDI1_WP2_INC_DIR="${WP2_INC_DIR}" bash ./check.sh ) > "${LOGS}/contracts.log" 2>&1 || rc=$?
  skips="$(grep -Ec '\[check\] SKIP' "${LOGS}/contracts.log" || :)"
  [[ -z "${skips}" ]] && skips=0
  summ="$(sed -n 's/.*SKIP=\([0-9][0-9]*\).*/\1/p' "${LOGS}/contracts.log" | tail -n1)"
  if [[ "${rc}" -ne 0 ]]; then
    record FAIL contracts "check.sh exit ${rc}, see logs/contracts.log"
  elif [[ "${skips}" -ne 0 || ( -n "${summ}" && "${summ}" -ne 0 ) ]]; then
    record FAIL contracts "KC-13: check.sh reported SKIP (lines=${skips}, SUMMARY SKIP=${summ:-none})"
  else
    record PASS contracts "check.sh exit 0, SKIP=0"
  fi
fi


# ---------------------------------------------------------------- contract pack + WP copies vs pinned manifest
# Reference: ci/contracts.manifest.sha256 (contracts v1.2 frozen baseline). Re-pinning = swap that file.
MANIFEST="${CI_DIR}/contracts.manifest.sha256"
MANIFEST_SHA256="eb267e7bb3ae45b74f502796d19b38aea173632f307c60f4c79e0911ab2a20cb"
if [[ "${SKIP_CONTRACTS}" -eq 0 ]]; then
  if [[ -f "${MANIFEST}" ]] && [[ "$(sha256sum "${MANIFEST}" | cut -d' ' -f1)" != "${MANIFEST_SHA256}" ]]; then
    record FAIL "pinned manifest" "ci/contracts.manifest.sha256 differs from its pinned sha256 (tampered)"
  fi
  if [[ ! -f "${MANIFEST}" ]]; then
    record FAIL "pinned manifest" "ci/contracts.manifest.sha256 missing"
  elif [[ -z "${CONTRACTS}" ]]; then
    record FAIL "pinned manifest" "Lead contracts not found"
  else
    python3 "${CI_DIR}/scripts/check_contracts_manifest.py" --manifest "${MANIFEST}" --pack "${CONTRACTS}"       --wp-root "${KDI1_DIR}" > "${LOGS}/contract_manifest.log" 2>&1 || record FAIL "pinned manifest" "checker error, see logs/contract_manifest.log"
    while IFS= read -r line; do
      case "${line}" in
        PASS\ \|*) record PASS "$(echo "${line}" | awk -F' \| ' '{print $2}')" "$(echo "${line}" | awk -F' \| ' '{print $3}')" ;;
        FAIL\ \|*) record FAIL "$(echo "${line}" | awk -F' \| ' '{print $2}')" "$(echo "${line}" | awk -F' \| ' '{print $3}')" ;;
        NOTE\ \|*) record NOTE "$(echo "${line}" | awk -F' \| ' '{print $2}')" "$(echo "${line}" | awk -F' \| ' '{print $3}')" ;;
      esac
    done < "${LOGS}/contract_manifest.log"
  fi
fi

# ---------------------------------------------------------------- per-WP gates
coverage_gate() { # coverage_gate <wp> <capture_dir>
  # <capture_dir> holds coverage data harvested while build_host.sh ran (any layout),
  # stored as <variant>/<n>_<file>.gcda|gcno plus <n>.src with the original directory.
  # scripts/coverage_union.py unions line/branch/MCDC over all test executables per module.
  # WP8-F2: a variant directory with no .gcda file fails. A variant whose .gcda files
  # are all excluded test/stub objects is a NOTE only if another variant of the same WP
  # reported production modules; otherwise it fails closed.
  local wp="$1" cap="$2"
  local vdir variant rc out n_files n_bad detail nv
  local found=0 prod=0
  local note_variants=()
  for vdir in "${cap}"/*; do
    [[ -d "${vdir}" ]] || continue
    found=1
    variant="$(basename "${vdir}")"
    rc=0
    out="$(python3 "${CI_DIR}/scripts/coverage_union.py" "${vdir}" 2>&1)" || rc=$?
    printf '%s\n' "${out}" > "${LOGS}/${wp}_gcov_${variant}.log"
    if [[ "${rc}" -eq 2 ]]; then
      record FAIL "${wp} coverage ${variant}" "gcov error, see logs/${wp}_gcov_${variant}.log"
      continue
    fi
    if grep -q '^FAIL no .gcda' <<< "${out}"; then
      record FAIL "${wp} coverage ${variant}" "no .gcda coverage files in this variant directory"
      continue
    fi
    if grep -q '^NOTE only test/stub' <<< "${out}"; then
      note_variants+=("${variant}")
      continue
    fi
    n_files="$(awk '/^MODULE /{c++} END{print c+0}' <<< "${out}")"
    n_bad="$(awk '/^MODULE / && $0 !~ /L100\.00 B100\.00 M100\.00/{c++} END{print c+0}' <<< "${out}")"
    detail="$(grep '^MODULE ' <<< "${out}" | awk '{ printf " %s(%s/%s/%s)", $2, $3, $4, $5 }')"
    if [[ "${n_files}" -eq 0 ]]; then
      record FAIL "${wp} coverage ${variant}" "no module coverage reported, see logs/${wp}_gcov_${variant}.log"
    elif [[ "${n_bad}" -ne 0 || "${rc}" -ne 0 ]]; then
      prod=1
      record FAIL "${wp} coverage ${variant}" "${n_bad}/${n_files} modules below 100%:${detail}"
    else
      prod=1
      record PASS "${wp} coverage ${variant}" "${n_files} modules 100% line/branch/MCDC (union over test executables):${detail}"
    fi
  done
  for nv in "${note_variants[@]}"; do
    if [[ "${prod}" -eq 1 ]]; then
      record NOTE "${wp} coverage ${nv}" "only test/stub coverage objects in this directory; another variant reported production modules"
    else
      record FAIL "${wp} coverage ${nv}" "only test/stub coverage objects and no variant of ${wp} reported production modules"
    fi
  done
  if [[ "${found}" -eq 0 ]]; then
    record FAIL "${wp} coverage" "no .gcda coverage data observed during build_host.sh"
  fi
}

# Harvest coverage objects from any layout while the WP gate runs. Some WPs delete
# out_host on exit (trap), and WP1 writes to a fixed temp dir, so poll and keep the
# newest copy of every .gcda/.gcno seen.
harvest_once() { # harvest_once <wp> <copy_dir> <capture_dir>
  local wp="$1" d="$2" cap="$3" gc dir rel variant idx base
  local roots=("${d}")
  if [[ "${wp}" == "platform" && "${PLATFORM_TMP_ACTIVE:-0}" -eq 1 && -d "${PLATFORM_TMP_OUT}" ]]; then roots+=("${PLATFORM_TMP_OUT}"); fi
  while IFS= read -r -d '' gc; do
    dir="$(dirname "${gc}")"
    base="$(basename "${gc}" .gcda)"
    rel="${dir#"${d}/"}"
    rel="${rel#"${PLATFORM_TMP_OUT}/"}"
    [[ "${dir}" == "${d}" || "${dir}" == "${PLATFORM_TMP_OUT}" ]] && rel="root"
    variant="$(printf '%s' "${rel}" | tr '/' '_')"
    mkdir -p "${cap}/${variant}"
    idx=""
    local f
    for f in "${cap}/${variant}"/*.src; do
      [[ -f "${f}" ]] || continue
      if [[ "$(cat "${f}")" == "${dir}/${base}" ]]; then idx="$(basename "${f}" .src)"; break; fi
    done
    if [[ -z "${idx}" ]]; then
      idx="$(find "${cap}/${variant}" -name '*.src' | wc -l)"
      printf '%s' "${dir}/${base}" > "${cap}/${variant}/${idx}.src"
    fi
    cp -p "${gc}" "${cap}/${variant}/${idx}_${base}.gcda" 2>/dev/null || :
    [[ -f "${dir}/${base}.gcno" ]] && cp -p "${dir}/${base}.gcno" "${cap}/${variant}/${idx}_${base}.gcno" 2>/dev/null || :
  done < <(find "${roots[@]}" -name '*.gcda' -newer "${OUT}/capture/${wp}.marker" -print0 2>/dev/null)
  # cppcheck reports written by the WP gate (multi-config). Names differ by WP:
  # cppcheck_raw.txt (WP1), cppcheck_revd_*.txt, cppcheck_target_*.txt,
  # cppcheck_d*.txt, cppcheck_host_d*.txt. Harvest while build_host.sh runs,
  # because the WP EXIT trap deletes out_host before this function returns.
  # Copy only a report whose size and mtime are unchanged since the previous
  # poll, so a report still being written is not captured half-finished.
  # A later stable copy overwrites the previous one. If the trap removes the
  # file, the last stable copy stays in the capture directory.
  while IFS= read -r -d '' gc; do
    local key side prev cur dest
    key="$(printf '%s' "${gc}" | sha256sum | cut -c1-12)"
    side="${cap}/.cpp_seen_${key}"
    dest="${cap}/cppcheck_${key}.txt"
    cur="$(stat -c '%s %Y' "${gc}" 2>/dev/null || true)"
    [[ -n "${cur}" ]] || continue
    prev=""
    [[ -f "${side}" ]] && prev="$(cat "${side}")"
    printf '%s\n' "${cur}" > "${side}"
    # Stable across two polls: copy. After build_host.sh has exited, a report
    # that is still present is complete, so copy it even on the first sighting.
    if [[ "${CPP_HARVEST_FINAL:-0}" -eq 1 ]] || [[ -n "${prev}" && "${prev}" == "${cur}" ]]; then
      cp -p "${gc}" "${dest}" 2>/dev/null || :
    fi
  done < <(find "${roots[@]}" -type f -name 'cppcheck*.txt' ! -name 'cppcheck_allowlist.txt' -newer "${OUT}/capture/${wp}.marker" -print0 2>/dev/null)
}

fr12_gate() { # fr12_gate <wp> <copy_dir> <capture_dir>
  # FR-12 is strict for every WP (line/symbol key required).
  local wp="$1" d="$2" cap="$3" al="$2/scripts/cppcheck_allowlist.txt"
  if [[ ! -f "${al}" ]]; then
    record FAIL "${wp} FR-12" "no scripts/cppcheck_allowlist.txt"
    return
  fi
  local strict=(--strict-fr12)  # FR-12 is strict for every WP
  local dev="${d}/docs/deviations.md"
  local log="${LOGS}/${wp}_fr12.log"
  local reports=()
  local f
  for f in "${cap}"/cppcheck_*.txt; do [[ -f "${f}" ]] && reports+=("${f}"); done
  local rc=0
  if [[ ! -d "${d}/src" ]]; then
    rc=0
    python3 "${CI_DIR}/scripts/check_cppcheck_allowlist.py" --allowlist "${al}" --root "${d}" --deviations "${dev}" --format-only "${strict[@]}" > "${log}" 2>&1 || rc=$?
    if [[ "${rc}" -eq 0 ]] && grep -q '^NOTE FR-12' "${log}"; then record NOTE "${wp} FR-12" "format only (no src/): $(grep '^NOTE FR-12' "${log}")"
    elif [[ "${rc}" -eq 0 ]]; then record PASS "${wp} FR-12" "format only (no src/)"
    else record FAIL "${wp} FR-12" "format check failed, see logs/${wp}_fr12.log"; fi
    return
  fi
  # Use only the WP's own multi-config cppcheck reports. Do not fall back to a
  # generic cppcheck rerun: that rerun drops host stubs and WP target macros and
  # applies suppressions the WP gate does not use, which falsely reports stale
  # or undocumented allowlist entries. Zero harvested reports fails closed.
  if [[ "${#reports[@]}" -eq 0 ]]; then
    record FAIL "${wp} FR-12" "no cppcheck report harvested from the WP gate (fail closed)"
    return
  fi
  python3 "${CI_DIR}/scripts/check_cppcheck_allowlist.py" --allowlist "${al}" --root "${d}" --deviations "${dev}" "${strict[@]}" "${reports[@]}" > "${log}" 2>&1 || rc=$?
  local summ; summ="$(grep -E '^(SUMMARY|NOTE FR-12|FAIL)' "${log}" | tr '\n' ';' || :)"
  if [[ "${rc}" -eq 0 ]]; then
    if grep -q '^NOTE FR-12' "${log}"; then
      record NOTE "${wp} FR-12" "${summ}"
    else
      record PASS "${wp} FR-12" "${summ}"
    fi
  else
    record FAIL "${wp} FR-12" "${summ} see logs/${wp}_fr12.log"
  fi
}

cmake_gate() { # cmake_gate <wp> <copy_dir>
  local wp="$1" d="$2" b rc
  if [[ ! -f "${d}/CMakeLists.txt" ]]; then
    record FAIL "${wp} cmake" "no CMakeLists.txt"
    return
  fi
  for rev in 0 1; do
    b="${OUT}/cmake/${wp}/host_revd_${rev}"
    rc=0
    # WP7 host CMake defines KDI1_SUPERVISION_TEST_HOOKS for every non-cross
    # build, and RELEASE + that define hits the mandatory #error guard.
    # WP6 host CMake likewise defines SERVICE_TEST_HOOKS and
    # SERVICE_HOST_BOUNDED_LOOP, which its RELEASE #error guard rejects.
    # Both WPs' own host CMake steps use DEBUG. Keep RELEASE for every other WP.
    # The guards themselves are not changed; the shared gate still negative-compiles them.
    local host_profile=(-DKDI1_BUILD_PROFILE=RELEASE -DBUILD_PROFILE_RELEASE=ON)
    if [[ "${wp}" == "supervision" || "${wp}" == "service" ]]; then
      host_profile=(-DKDI1_BUILD_PROFILE=DEBUG)
    fi
    {
      cmake -S "${d}" -B "${b}" -G Ninja \
        -DKDI1_BOARD_REV_D="${rev}" -DSAFETY_CTRL_BOARD_REV_D="${rev}" \
        "${host_profile[@]}" \
        && cmake --build "${b}" \
        && ctest --test-dir "${b}" --output-on-failure
    } > "${LOGS}/${wp}_cmake_host_revd_${rev}.log" 2>&1 || rc=$?
    if [[ "${rc}" -eq 0 ]]; then
      record PASS "${wp} cmake host REV_D=${rev}" "configure+build+ctest exit 0"
    else
      record FAIL "${wp} cmake host REV_D=${rev}" "exit ${rc}, see logs/${wp}_cmake_host_revd_${rev}.log"
    fi
  done
  # WP6/WP7: in addition to the DEBUG host tests above, build the production
  # library on the host as RELEASE with the test-hook definitions removed.
  if [[ "${wp}" == "supervision" || "${wp}" == "service" ]]; then
    for rev in 0 1; do
      b="${OUT}/cmake/${wp}/host_release_nohooks_revd_${rev}"
      rc=0
      {
        cmake -S "${d}" -B "${b}" -G Ninja \
          -DKDI1_BOARD_REV_D="${rev}" -DSAFETY_CTRL_BOARD_REV_D="${rev}" \
          -DKDI1_BUILD_PROFILE=RELEASE -DBUILD_PROFILE_RELEASE=ON \
          -DCMAKE_EXPORT_COMPILE_COMMANDS=ON \
          -DCMAKE_PROJECT_INCLUDE="${CI_DIR}/scripts/kdi1_host_release_nohooks.cmake" \
          && cmake --build "${b}" --target "kdi1_${wp}" \
          && python3 "${CI_DIR}/scripts/kdi1_check_host_release.py" "${b}" "${wp}" "${CI_DIR}/hook_defines/${wp}.txt"
      } > "${LOGS}/${wp}_cmake_host_release_nohooks_revd_${rev}.log" 2>&1 || rc=$?
      if [[ "${rc}" -eq 0 ]]; then
        record PASS "${wp} cmake host RELEASE nohooks REV_D=${rev}" "configure+build exit 0; production library RELEASE, test hooks off"
      else
        record FAIL "${wp} cmake host RELEASE nohooks REV_D=${rev}" "exit ${rc}, see logs/${wp}_cmake_host_release_nohooks_revd_${rev}.log"
      fi
    done
  fi
  local tc=""
  for t in "${d}"/cmake/*.cmake; do
    [[ -f "${t}" ]] && tc="${t}" && break
  done
  if [[ -z "${tc}" ]]; then
    record NOTE "${wp} cmake M7" "no cmake/*.cmake toolchain file; M7 build covered by build_host.sh only"
    return
  fi
  for rev in 0 1; do
    b="${OUT}/cmake/${wp}/m7_revd_${rev}"
    rc=0
    {
      cmake -S "${d}" -B "${b}" -G Ninja -DCMAKE_TOOLCHAIN_FILE="${tc}" \
        -DKDI1_BOARD_REV_D="${rev}" -DSAFETY_CTRL_BOARD_REV_D="${rev}" \
        -DKDI1_BUILD_PROFILE=RELEASE -DBUILD_PROFILE_RELEASE=ON \
        && "${HEAVY}" cmake --build "${b}"
    } > "${LOGS}/${wp}_cmake_m7_revd_${rev}.log" 2>&1 || rc=$?
    if [[ "${rc}" -eq 0 ]]; then
      record PASS "${wp} cmake M7 REV_D=${rev}" "configure+build exit 0 ($(basename "${tc}"))"
    else
      record FAIL "${wp} cmake M7 REV_D=${rev}" "exit ${rc}, see logs/${wp}_cmake_m7_revd_${rev}.log"
    fi
  done
}

sweep_gate() { # sweep_gate <label> <dir>
  local label="$1" dir="$2" rc=0 hits
  # Pattern assembled from fragments so this script does not match itself.
  local pat
  pat="stein""metz|steen""metz|m""c0|m""c_if|\\bm""c_|\\bm""c\\b|ava""lanche|/home/""box|/work""space|sand-""data"
  hits="$(rg --hidden -i -n --glob '!**/out/**' --glob '!**/out_host/**' "${pat}" "${dir}" 2>&1)" || rc=$?
  if [[ "${rc}" -eq 1 ]]; then
    record PASS "${label} rg sweep" "0 hits"
  elif [[ "${rc}" -eq 0 ]]; then
    printf '%s\n' "${hits}" > "${LOGS}/${label}_sweep.log"
    record FAIL "${label} rg sweep" "$(printf '%s\n' "${hits}" | wc -l) hits, see logs/${label}_sweep.log"
  else
    record FAIL "${label} rg sweep" "rg error exit ${rc}"
  fi
}

for wp in "${WPS[@]}"; do
  d="${WORK}/kdi1/${wp}"
  [[ -d "${d}" ]] || continue
  echo "=== ${wp}: scripts/build_host.sh ==="
  rc=0
  cap="${OUT}/capture/${wp}"
  rm -rf "${cap}"; mkdir -p "${cap}"
  PLATFORM_TMP_ACTIVE=0
  plat_marker="${OUT}/capture/${wp}.marker"
  touch "${plat_marker}"
  if [[ "${wp}" == "platform" ]]; then PLATFORM_TMP_ACTIVE=1; fi
  ( cd "${d}" && bash scripts/build_host.sh ) > "${LOGS}/${wp}_build_host.log" 2>&1 &
  bpid=$!
  while kill -0 "${bpid}" 2>/dev/null; do
    harvest_once "${wp}" "${d}" "${cap}"
    sleep 0.5
  done
  wait "${bpid}" || rc=$?
  CPP_HARVEST_FINAL=1
  harvest_once "${wp}" "${d}" "${cap}"
  CPP_HARVEST_FINAL=0
  tests="$(grep -Eo '[0-9]+ Tests [0-9]+ Failures [0-9]+ Ignored' "${LOGS}/${wp}_build_host.log" | tr '\n' ';' || echo 'none-reported;')"
  cpp="$(grep -E 'cppcheck summary' "${LOGS}/${wp}_build_host.log" | sed 's/^ *//' | tr '\n' ';' || echo 'no cppcheck summary')"
  if [[ "${rc}" -eq 0 ]]; then
    record PASS "${wp} build_host.sh" "exit 0; tests: ${tests:-n/a}; ${cpp:-no cppcheck summary}"
  else
    record FAIL "${wp} build_host.sh" "exit ${rc}, see logs/${wp}_build_host.log"
  fi
  coverage_gate "${wp}" "${cap}"
  fr12_gate "${wp}" "${d}" "${cap}"
  cmake_gate "${wp}" "${d}"
done

# ---------------------------------------------------------------- sweeps
for wp in "${WPS[@]}"; do
  [[ -d "${KDI1_DIR}/${wp}" ]] && sweep_gate "${wp}" "${KDI1_DIR}/${wp}"
done
sanitize_logs
sweep_gate ci "${CI_DIR}"

# ---------------------------------------------------------------- read-only proof
if [[ "${#SNAP_DIRS[@]}" -gt 0 ]]; then
snapshot "${SNAP_DIRS[@]}" > "${OUT}/src_after.sha256"
if cmp -s "${OUT}/src_before.sha256" "${OUT}/src_after.sha256"; then
  record PASS "source trees read-only" "sha256 of ${SNAP_DIRS[*]} unchanged"
else
  record FAIL "source trees read-only" "a WP tree changed during the run (or a parallel worker wrote it)"
fi
fi
if [[ -n "${CONTRACTS}" ]]; then
  ( cd "${CONTRACTS}" && find . -type f -print0 | sort -z | xargs -0 sha256sum ) > "${OUT}/contracts_after.sha256"
  if cmp -s "${OUT}/contracts_before.sha256" "${OUT}/contracts_after.sha256"; then
    record PASS "contracts read-only" "sha256 unchanged"
  else
    record FAIL "contracts read-only" "contract pack changed during the run"
  fi
fi

sanitize_logs
echo "=== Result: ${FAILS} failed gate(s), ${NOTES} note(s) ===" | tee -a "${SUMMARY}"
if [[ "${FAILS}" -ne 0 ]]; then exit 1; fi
exit 0
