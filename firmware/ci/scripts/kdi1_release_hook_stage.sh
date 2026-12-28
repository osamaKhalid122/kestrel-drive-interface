#!/usr/bin/env bash
# Kestrel Drive Interface (KDI-1) - WP8 shared gate: RELEASE test-hook stage
# (Lead ask-hxq5zn, systemic ruling; ask-ehob2z / WP4-14 host-stub and test TUs).
#
# Usage: kdi1_release_hook_stage.sh <wp> <root>
#
# 1. Negative compile, production TUs (<root>/src/**/*.c except src/stubs):
#    for every declared define, compile with arm-none-eabi-gcc
#    -DBUILD_PROFILE_RELEASE -D<define>. At least one production TU must be
#    rejected by an #error guard. If every production TU compiles, the gate fails.
# 2. Negative compile, every host-only TU the WP owns: src/stubs/*.c, tests/**/*.c
#    and other host-only *.c outside src/, contracts/ and vendored Unity.
#    EACH such TU must fail with -DBUILD_PROFILE_RELEASE -D<define>, and the
#    failure must be an #error guard (in the TU or in a header it includes).
#    A host-only TU that compiles successfully fails the gate, even when its
#    only guard came from an included header that was stripped.
# 3. nm check: compile every production TU for the Cortex-M7 with
#    -DBUILD_PROFILE_RELEASE and no hook define, then require that no symbol
#    matching *_test_* (or a name listed in hook_defines/<wp>.symbols) is defined.
#    Any *.elf left under out_host is scanned the same way.
#
# Declared defines: ci/hook_defines/<wp>.txt, unioned with TEST_HOOK_DEFINES=(...)
# in <root>/scripts/build_host.sh when that array is present.
# Output objects go to <root>/out_host/release_hooks, removed by the caller's
# out_host EXIT trap.
# Exit: 0 pass, 1 fail.
set -uo pipefail

if [[ $# -ne 2 ]]; then echo "usage: kdi1_release_hook_stage.sh <wp> <root>" >&2; exit 2; fi
wp="$1"
root="$(cd -P -- "$2" && pwd -P)" || exit 2
here="$(cd -P -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd -P)"
cfg="${here}/../hook_defines/${wp}.txt"
fails=0

if [[ ! -f "${cfg}" ]]; then
  echo "FAIL release-hook stage: no hook-define declaration ci/hook_defines/${wp}.txt"
  exit 1
fi

declare -A seen=()
defines=()
add_def() {
  local d="$1"
  [[ -z "${d}" ]] && return 0
  [[ -n "${seen[${d}]:-}" ]] && return 0
  seen[${d}]=1
  defines+=("${d}")
}
while IFS= read -r line; do
  add_def "${line}"
done < <(grep -vE '^[[:space:]]*(#|$)' "${cfg}" | tr -d ' \t\r')

if [[ -f "${root}/scripts/build_host.sh" ]]; then
  while IFS= read -r arr; do
    for tok in ${arr}; do
      tok="${tok//\"/}"
      [[ "${tok}" =~ ^[A-Za-z_][A-Za-z0-9_]*$ ]] && add_def "${tok}"
    done
  done < <(sed -n 's/^[[:space:]]*TEST_HOOK_DEFINES=(\([^)]*\)).*/\1/p' "${root}/scripts/build_host.sh")
fi

if [[ "${#defines[@]}" -eq 0 ]]; then
  echo "FAIL release-hook stage: ci/hook_defines/${wp}.txt declares no hook define"
  exit 1
fi

out="${root}/out_host/release_hooks"
rm -rf -- "${out}"
mkdir -p "${out}"

# Sibling WP includes are resolved from the kdi1 root (the directory that
# contains ci/), not from $root/.., so a WP nested at _wip/<name> still finds them.
# KDI1_ROOT overrides that root when set.
if [[ -n "${KDI1_ROOT:-}" ]]; then
  kdi1_root="$(cd -P -- "${KDI1_ROOT}" && pwd -P)" || exit 2
else
  kdi1_root="$(cd -P -- "${here}/../.." && pwd -P)" || exit 2
fi

incs=()
for d in include src src/stubs tests tests/unity tests/stubs tests/fakes \
         contracts/include contracts/stubs contracts/frozen contracts/wp1 contracts/wp2 contracts/upstream; do
  [[ -d "${root}/${d}" ]] && incs+=("-I${root}/${d}")
done
for sib in safety_ctrl platform can_inv vbat eth_net service supervision; do
  [[ -d "${kdi1_root}/${sib}/include" ]] && incs+=("-I${kdi1_root}/${sib}/include")
done

mapfile -d '' prod < <(find "${root}/src" -name '*.c' -not -path '*/stubs/*' -print0 2>/dev/null | sort -z)
if [[ "${#prod[@]}" -eq 0 ]]; then
  echo "FAIL release-hook stage: no production sources in src/"
  exit 1
fi

host=()
while IFS= read -r -d '' s; do
  rel="${s#"${root}/"}"
  case "${rel}" in
    contracts/*|*/contracts/*) continue ;;
    */unity/*|unity/*|unity.c|*/unity.c) continue ;;
    third_party/*|*/third_party/*)
      echo "SKIP release-hook vendored: ${rel}"
      continue ;;
    out_host/*|out/*|build/*) continue ;;
    src/stubs/*) host+=("${s}") ;;
    src/*) continue ;;
    *) host+=("${s}") ;;
  esac
done < <(find "${root}" \( -path "${root}/out_host" -o -path "${root}/out" -o -path "${root}/build" \) -prune -o -name '*.c' -print0 | sort -z)

m7=(-mcpu=cortex-m7 -mthumb -mfloat-abi=hard -mfpu=fpv5-d16 -std=c11 -O2 -ffreestanding)
common=(-DBUILD_PROFILE_RELEASE=1 -DKDI1_BOARD_REV_D=1 -DSAFETY_CTRL_BOARD_REV_D=1 -DKDI1_BOARD_REV_E=1)

objname() { # objname <path> -> flat name
  local rel="${1#"${root}/"}"
  rel="${rel%.c}"
  printf '%s' "${rel//\//_}"
}

# ---- 1. negative compile: production TUs ------------------------------------
for def in "${defines[@]}"; do
  rejected=0
  guard=0
  for s in "${prod[@]}"; do
    b="$(objname "${s}")"
    log="${out}/neg_${def}_${b}.log"
    if arm-none-eabi-gcc "${m7[@]}" "${common[@]}" "-D${def}=1" "${incs[@]}" -c "${s}" -o "${out}/neg_${def}_${b}.o" > "${log}" 2>&1; then
      :
    else
      rejected=$((rejected + 1))
      if grep -q '#error' "${log}"; then guard=$((guard + 1)); fi
    fi
  done
  if [[ "${rejected}" -eq 0 ]]; then
    echo "FAIL release-hook negative compile: -DBUILD_PROFILE_RELEASE -D${def} compiled all ${#prod[@]} production TUs (missing RELEASE #error guard)"
    fails=$((fails + 1))
  elif [[ "${guard}" -eq 0 ]]; then
    echo "FAIL release-hook negative compile: -D${def} failed in ${rejected} production TU(s) but not with an #error guard"
    fails=$((fails + 1))
  else
    echo "PASS release-hook negative compile: -DBUILD_PROFILE_RELEASE -D${def} rejected by #error in ${guard} production TU(s)"
  fi
done

# ---- 2. negative compile: every host-stub and test TU -----------------------
if [[ "${#host[@]}" -eq 0 ]]; then
  echo "NOTE release-hook host-only: no host-stub or test TU owned by ${wp}"
else
  for def in "${defines[@]}"; do
    bad=0
    ok=0
    for s in "${host[@]}"; do
      rel="${s#"${root}/"}"
      b="$(objname "${s}")"
      log="${out}/host_${def}_${b}.log"
      if arm-none-eabi-gcc "${m7[@]}" "${common[@]}" "-D${def}=1" "${incs[@]}" -c "${s}" -o "${out}/host_${def}_${b}.o" > "${log}" 2>&1; then
        echo "FAIL release-hook host-only: ${rel} compiled with -DBUILD_PROFILE_RELEASE -D${def} (missing RELEASE #error guard)"
        bad=$((bad + 1))
      elif grep -q '#error' "${log}"; then
        ok=$((ok + 1))
      else
        echo "FAIL release-hook host-only: ${rel} failed with -DBUILD_PROFILE_RELEASE -D${def} but not with an #error guard: $(grep -m1 -E 'error' "${log}" | cut -c1-140)"
        bad=$((bad + 1))
      fi
    done
    if [[ "${bad}" -eq 0 ]]; then
      echo "PASS release-hook host-only: all ${ok} host-stub/test TU(s) rejected by #error for -D${def}"
    else
      fails=$((fails + 1))
    fi
  done
fi

# ---- 3. nm check on M7 RELEASE objects ---------------------------------------
rel_objs=()
build_fail=0
for s in "${prod[@]}"; do
  b="$(objname "${s}")"
  if arm-none-eabi-gcc "${m7[@]}" "${common[@]}" "${incs[@]}" -c "${s}" -o "${out}/rel_${b}.o" > "${out}/rel_${b}.log" 2>&1; then
    rel_objs+=("${out}/rel_${b}.o")
  else
    echo "FAIL release-hook nm: M7 RELEASE compile failed for ${s#"${root}/"}: $(grep -m1 -E 'error' "${out}/rel_${b}.log" | cut -c1-160)"
    build_fail=1
  fi
done
if [[ "${build_fail}" -ne 0 ]]; then
  fails=$((fails + 1))
elif [[ "${#rel_objs[@]}" -gt 0 ]]; then
  pat='_test_'
  extra=""
  if [[ -f "${here}/../hook_defines/${wp}.symbols" ]]; then
    extra="$(grep -vE '^[[:space:]]*(#|$)' "${here}/../hook_defines/${wp}.symbols" | tr -d ' \t\r' | paste -sd'|' -)"
    [[ -n "${extra}" ]] && pat="${pat}|${extra}"
  fi
  hits="$(arm-none-eabi-nm --defined-only "${rel_objs[@]}" 2>/dev/null | awk -v pat="${pat}" 'NF>=3 && $3 ~ pat {print $3}' | sort -u)"
  if [[ -n "${hits}" ]]; then
    echo "FAIL release-hook nm: hook symbol(s) present in M7 RELEASE objects: $(echo "${hits}" | tr '\n' ' ')"
    fails=$((fails + 1))
  else
    echo "PASS release-hook nm: no *_test_* hook symbol in ${#rel_objs[@]} M7 RELEASE object(s)"
  fi
fi

while IFS= read -r -d '' elf; do
  hits="$(arm-none-eabi-nm --defined-only "${elf}" 2>/dev/null | awk 'NF>=3 && $3 ~ /_test_/ {print $3}' | sort -u)"
  if [[ -n "${hits}" ]]; then
    echo "FAIL release-hook nm: hook symbol(s) in $(basename "${elf}"): $(echo "${hits}" | tr '\n' ' ')"
    fails=$((fails + 1))
  fi
done < <(find "${root}/out_host" -type f -name '*.elf' -print0 2>/dev/null)

[[ "${fails}" -eq 0 ]]
