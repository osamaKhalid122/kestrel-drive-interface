#!/usr/bin/env bash
# Kestrel Drive Interface (KDI-1) - shared WP gate (Lead ask-54txai).
# Called by every WP scripts/build_host.sh. See docs/wp_gate_usage.md.
#
# Usage:
#   bash <ci>/scripts/kdi1_wp_gate.sh --wp NAME --root DIR --allowlist FILE \
#        --deviations FILE --dev-prefix DEV-N [--coverage-dir DIR ...] \
#        [--gcovr-json FILE ...] --cppcheck-report FILE [--cppcheck-report FILE ...]
#   source <ci>/scripts/kdi1_wp_gate.sh   then call kdi1_gate_install_cleanup DIR
#        to install: trap 'rm -rf DIR' EXIT (cleanup on every exit path).
#
# Checks:
#   1. strict FR-12 via check_cppcheck_allowlist.py: line/symbol keys required,
#      stale/unused entries fail, entry file and line must exist, every allowlist
#      DEV id must be in deviations.md.
#   2. reverse DEV check: every DEV id with the given prefix in deviations.md must
#      be referenced by the allowlist, unless its row says it is not an allowlist
#      deviation ("not a cppcheck", "not an allowlist", "not a MISRA").
#   3. coverage: gcov -b -g per production .gcda in each coverage dir; requires
#      "Lines executed:100.00%", "Taken at least once:100.00%" (when branches
#      exist) and "Condition outcomes covered:100.00%". Missing condition data
#      (build without -fcondition-coverage) FAILS.
#   4. naming sweep over the WP tree (out/ and out_host/ excluded).
#   5. cleanup: the EXIT cleanup trap must be installed for <root>/out_host.
# Exit: 0 all checks pass, 1 at least one failed, 2 usage error.

KDI1_GATE_DIR="$(cd -P -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd -P)"

kdi1_gate_install_cleanup() { # kdi1_gate_install_cleanup <dir>
  if [[ $# -ne 1 || -z "$1" ]]; then echo "usage: kdi1_gate_install_cleanup <dir>" >&2; return 2; fi
  KDI1_GATE_CLEANUP_DIR="$(cd -P -- "$(dirname -- "$1")" 2>/dev/null && pwd -P)/$(basename -- "$1")"
  export KDI1_GATE_CLEANUP_DIR
  # shellcheck disable=SC2064  # expand now so the path is fixed at install time
  trap "rm -rf -- '${KDI1_GATE_CLEANUP_DIR}'" EXIT
}

kdi1_wp_gate_main() {
  set -uo pipefail
  local wp="" root="" allowlist="" deviations="" prefix=""
  local cov_dirs=() reports=() gcovr_json=()
  while [[ $# -gt 0 ]]; do
    case "$1" in
      --wp) wp="${2:-}"; shift 2 ;;
      --root) root="${2:-}"; shift 2 ;;
      --allowlist) allowlist="${2:-}"; shift 2 ;;
      --deviations) deviations="${2:-}"; shift 2 ;;
      --dev-prefix) prefix="${2:-}"; shift 2 ;;
      --coverage-dir) cov_dirs+=("${2:-}"); shift 2 ;;
      --gcovr-json) gcovr_json+=("${2:-}"); shift 2 ;;
      --cppcheck-report) reports+=("${2:-}"); shift 2 ;;
      -h|--help) sed -n '2,22p' "${KDI1_GATE_DIR}/kdi1_wp_gate.sh"; return 0 ;;
      *) echo "kdi1_wp_gate: unknown argument: $1" >&2; return 2 ;;
    esac
  done
  if [[ -z "${wp}" || -z "${root}" || -z "${allowlist}" || -z "${deviations}" || -z "${prefix}" ]]; then
    echo "kdi1_wp_gate: --wp, --root, --allowlist, --deviations and --dev-prefix are required" >&2
    return 2
  fi
  if [[ ! -d "${root}" ]]; then echo "kdi1_wp_gate: root not found" >&2; return 2; fi
  root="$(cd -P -- "${root}" && pwd -P)"
  local fails=0
  local glog
  glog="$(mktemp -d "${TMPDIR:-/tmp}/kdi1_gate.XXXXXX")" || return 2

  echo "=== kdi1_wp_gate: ${wp} ==="
  echo "gate fingerprint: $(bash "${KDI1_GATE_DIR}/kdi1_gate_fingerprint.sh")"

  # ---- 1. strict FR-12 -------------------------------------------------------
  if [[ ! -f "${allowlist}" ]]; then
    echo "FAIL FR-12: allowlist not found"; fails=$((fails + 1))
  elif [[ "${#reports[@]}" -eq 0 ]]; then
    echo "FAIL FR-12: no --cppcheck-report supplied"; fails=$((fails + 1))
  else
    local rc=0
    python3 "${KDI1_GATE_DIR}/check_cppcheck_allowlist.py" --allowlist "${allowlist}" --root "${root}" \
      --deviations "${deviations}" --strict-fr12 "${reports[@]}" > "${glog}/fr12.log" 2>&1 || rc=$?
    sed 's/^/  /' "${glog}/fr12.log"
    if [[ "${rc}" -eq 0 ]]; then echo "PASS FR-12 strict"; else echo "FAIL FR-12 strict (exit ${rc})"; fails=$((fails + 1)); fi
  fi

  # ---- 2. reverse DEV cross-check -------------------------------------------
  if [[ -f "${deviations}" && -f "${allowlist}" ]]; then
    local rev_rc=0
    python3 "${KDI1_GATE_DIR}/kdi1_dev_reverse.py" "${allowlist}" "${deviations}" "${prefix}" || rev_rc=$?
    if [[ "${rev_rc}" -ne 0 ]]; then
      fails=$((fails + 1))
    fi
  else
    echo "FAIL DEV cross-check: deviations.md or allowlist missing"; fails=$((fails + 1))
  fi

  # ---- 3. coverage ------------------------------------------------------------
  if [[ "${#cov_dirs[@]}" -eq 0 && "${#gcovr_json[@]}" -eq 0 ]]; then
    echo "FAIL coverage: no --coverage-dir or --gcovr-json supplied"; fails=$((fails + 1))
  fi
  local d gc base mod srcdir rep lp bt cond n_mod skipped
  local skip_log=()
  for d in "${cov_dirs[@]}"; do
    if [[ ! -d "${d}" ]]; then echo "FAIL coverage: directory not found: $(basename "${d}")"; fails=$((fails + 1)); continue; fi
    n_mod=0
    while IFS= read -r -d '' gc; do
      base="$(basename "${gc}" .gcda)"
      mod="${base##*-}"
      srcdir="$(dirname "${gc}")"
      rep="$(cd "${glog}" && gcov -b -g "${gc}" 2>&1)"
      # Explicit exclusions: Unity, test sources, and objects built from tests/ or stubs/.
      case "${mod}" in unity|test_*) continue ;; esac
      case "${srcdir}/" in */tests/*|*/stubs/*|*/fakes/*) continue ;; esac
      # Objects whose source is outside <root>/src (test mains, harnesses) are not modules.
      srcf="$(printf '%s\n' "${rep}" | sed -n "s/^File '\(.*\)'/\1/p" | head -n1)"
      case "${srcf}" in "${root}/src/"*|src/*) ;; *) continue ;; esac
      n_mod=$((n_mod + 1))
      printf '%s\n' "${rep}" >> "${glog}/gcov.log"
      lp="$(printf '%s\n' "${rep}" | sed -n 's/^Lines executed:\([0-9.]*\)%.*/\1/p' | head -n1)"
      bt="$(printf '%s\n' "${rep}" | sed -n 's/^Taken at least once:\([0-9.]*\)%.*/\1/p' | head -n1)"
      cond="$(printf '%s\n' "${rep}" | sed -n 's/^Condition outcomes covered:\([0-9.]*\)%.*/\1/p' | head -n1)"
      gcno="${gc%.gcda}.gcno"
      flag=unknown
      if [[ -f "${gcno}" ]]; then
        frc=0
        python3 "${KDI1_GATE_DIR}/gcno_has_conditions.py" "${gcno}" >/dev/null 2>&1 || frc=$?
        if [[ "${frc}" -eq 0 ]]; then flag=yes; elif [[ "${frc}" -eq 1 ]]; then flag=no; fi
      fi
      if [[ "${flag}" != "yes" ]]; then
        echo "FAIL coverage $(basename "${d}") ${base}: built without -fcondition-coverage (no GCOV_TAG_CONDS in $(basename "${gcno}"), flag=${flag})"
        fails=$((fails + 1)); continue
      fi
      skipped=no
      if [[ -z "${cond}" ]]; then
        if printf '%s\n' "${rep}" | grep -qx 'No conditions' && printf '%s\n' "${rep}" | grep -qx 'No branches'; then
          # Lead ruling ask-rvoyff: skip the condition assert only when gcov reports
          # 0 conditions AND 0 branches, and only when the .gcno proves the flag.
          skipped=yes
          cond="100.00"
          skip_log+=("$(basename "${d}") ${base}")
          echo "SKIP condition assert: ${wp}/${base} (0 branches, 0 conditions)"
        else
          echo "FAIL coverage $(basename "${d}") ${base}: no 'Condition outcomes covered' (TU has branches or conditions; not a 0/0 TU)"
          fails=$((fails + 1)); continue
        fi
      fi
      if [[ -z "${bt}" ]]; then
        if printf '%s\n' "${rep}" | grep -q '^Branches executed:'; then bt="0.00"; else bt="100.00"; fi
      fi
      if [[ "${skipped}" == "yes" && "${lp}" == "100.00" && "${bt}" == "100.00" ]]; then
        : # skip already logged as its own line; not folded into PASS
      elif [[ "${lp}" == "100.00" && "${bt}" == "100.00" && "${cond}" == "100.00" ]]; then
        echo "PASS coverage $(basename "${d}") ${base}: L${lp} B(taken)${bt} M${cond}"
      else
        echo "FAIL coverage $(basename "${d}") ${base}: L${lp:-none} B(taken)${bt} M${cond}"
        fails=$((fails + 1))
      fi
    done < <(find "${d}" -name '*.gcda' -print0 | sort -z)
    if [[ "${n_mod}" -eq 0 ]]; then echo "FAIL coverage: no production .gcda in $(basename "${d}")"; fails=$((fails + 1)); fi
  done
  local j
  for j in "${gcovr_json[@]}"; do
    if [[ ! -f "${j}" ]]; then echo "FAIL coverage: gcovr json not found"; fails=$((fails + 1)); continue; fi
    local jrc=0
    python3 - "${j}" <<'PY' || jrc=$?
import json, sys
d = json.load(open(sys.argv[1]))
bad = 0
n = 0
for f in d.get("files", []):
    name = f["file"]
    if "/tests/" in "/" + name or "/stubs/" in "/" + name or name.startswith("tests/") or name.startswith("stubs/"):
        continue
    n += 1
    lines = [l for l in f["lines"] if not l.get("gcovr/noncode", False)]
    lc = sum(1 for l in lines if l.get("count", 0) > 0)
    br = [b for l in lines for b in l.get("branches", []) if not b.get("throw", False)]
    bt = sum(1 for b in br if b.get("count", 0) > 0)
    conds = [c for l in lines for c in l.get("conditions", [])]
    if br and not conds:
        print("FAIL coverage %s: no condition data (built without -fcondition-coverage?)" % name); bad += 1; continue
    lp = 100.0 if not lines else 100.0 * lc / len(lines)
    bp = 100.0 if not br else 100.0 * bt / len(br)
    ct = sum(c.get("count", 0) for c in conds)
    cc = sum(c.get("covered", 0) for c in conds)
    mp = 100.0 if ct == 0 else 100.0 * cc / ct
    ok = lp == 100.0 and bp == 100.0 and mp == 100.0
    print("%s coverage %s: L%.2f B(taken)%.2f M%.2f" % ("PASS" if ok else "FAIL", name, lp, bp, mp))
    if not ok:
        bad += 1
if n == 0:
    print("FAIL coverage: no production files in gcovr json"); bad += 1
sys.exit(1 if bad else 0)
PY
    if [[ "${jrc}" -ne 0 ]]; then fails=$((fails + 1)); fi
  done

  # ---- 3b. ASan + UBSan (mandatory for every WP, Lead ask-d55rod) -------------
  local san_rc=0
  python3 "${KDI1_GATE_DIR}/kdi1_sanitizer_stage.py" "${wp}" "${root}" || san_rc=$?
  if [[ "${san_rc}" -ne 0 ]]; then
    echo "FAIL sanitizer stage (ASan+UBSan)"; fails=$((fails + 1))
  else
    echo "PASS sanitizer stage (ASan+UBSan)"
  fi

  # ---- 3c. RELEASE test-hook negative compile + nm (Lead ask-hxq5zn) ---------
  local hook_rc=0
  bash "${KDI1_GATE_DIR}/kdi1_release_hook_stage.sh" "${wp}" "${root}" || hook_rc=$?
  if [[ "${hook_rc}" -ne 0 ]]; then
    echo "FAIL release-hook stage"; fails=$((fails + 1))
  else
    echo "PASS release-hook stage"
  fi

  # ---- 3d. production sources present in cppcheck/MISRA and clang-tidy (ask-lbvb27) ----
  local aset_rc=0
  python3 "${KDI1_GATE_DIR}/kdi1_analysis_set.py" "${root}" || aset_rc=$?
  if [[ "${aset_rc}" -ne 0 ]]; then
    echo "FAIL analysis-set stage"; fails=$((fails + 1))
  else
    echo "PASS analysis-set stage"
  fi

  # ---- bounded-loop structural stage ----------------------------------------
  local bl_rc=0
  python3 "${KDI1_GATE_DIR}/kdi1_bounded_loops.py" "${root}" || bl_rc=$?
  if [[ "${bl_rc}" -ne 0 ]]; then
    echo "FAIL bounded-loop stage"; fails=$((fails + 1))
  else
    echo "PASS bounded-loop stage"
  fi

  # ---- 4. naming sweep --------------------------------------------------------
  local pat hits rc=0
  pat="stein""metz|steen""metz|m""c0|m""c_if|\\bm""c_|\\bm""c\\b|ava""lanche|/home/""box|/work""space|sand-""data"
  hits="$(rg --hidden -i -n --glob '!**/out/**' --glob '!**/out_host/**' "${pat}" "${root}" 2>&1)" || rc=$?
  if [[ "${rc}" -eq 1 ]]; then echo "PASS naming sweep: 0 hits"
  elif [[ "${rc}" -eq 0 ]]; then echo "FAIL naming sweep: $(printf '%s\n' "${hits}" | wc -l) hits"; printf '%s\n' "${hits}" | sed 's/^/  /' | head -n 20; fails=$((fails + 1))
  else echo "FAIL naming sweep: rg exit ${rc}"; fails=$((fails + 1)); fi

  # ---- 5. cleanup trap installed ---------------------------------------------
  local want="${root}/out_host"
  if [[ "${KDI1_GATE_CLEANUP_DIR:-}" == "${want}" ]]; then
    echo "PASS cleanup: EXIT trap installed for out_host"
  else
    echo "FAIL cleanup: kdi1_gate_install_cleanup <root>/out_host not installed; out_host would be left behind"
    fails=$((fails + 1))
  fi

  if [[ "${#skip_log[@]}" -gt 0 ]]; then
    echo "SUMMARY condition-coverage skips (${#skip_log[@]}): ${skip_log[*]}"
  else
    echo "SUMMARY condition-coverage skips (0): none"
  fi
  rm -rf -- "${glog}"
  if [[ "${fails}" -ne 0 ]]; then echo "=== kdi1_wp_gate ${wp}: FAIL (${fails}) ==="; return 1; fi
  echo "=== kdi1_wp_gate ${wp}: PASS ==="
  return 0
}

# Run main only when executed, not when sourced.
if [[ "${BASH_SOURCE[0]}" == "$0" ]]; then
  kdi1_wp_gate_main "$@"
  exit $?
fi
