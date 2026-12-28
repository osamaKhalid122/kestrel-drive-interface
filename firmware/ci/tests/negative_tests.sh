#!/usr/bin/env bash
# WP8 negative tests N1..N14. Each fault is injected into a COPY of the WP trees
# under ci/out/neg (KDI1_TREE_ROOT); the real WP trees are never modified.
# Prints: ID | expected | actual exit | evidence
set -uo pipefail
CI_DIR="$(cd -P -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd -P)" || exit 1
KDI1="$(cd -P -- "${CI_DIR}/.." && pwd -P)"
FW="$(cd -P -- "${KDI1}/../.." && pwd -P)"
N="${CI_DIR}/out/neg"
LEAD=""
for c in "${KDI1}/contracts" "${FW}/lead/kdi1/contracts"; do [[ -f "${c}/check.sh" ]] && LEAD="${c}" && break; done
rm -rf "${N}"; mkdir -p "${N}"
fresh() { # fresh <name> -> copies kdi1 tree (without out dirs) to ${N}/<name>/kdi1
  local t="${N}/$1/kdi1"
  mkdir -p "${t}"
  # Dereference symlinks (-h): a WP directory that is a symlink must be copied as a
  # real directory, otherwise the injected faults below would be written through the
  # symlink into the original tree.
  ( cd "${KDI1}" && tar -h --exclude='*/out_host' --exclude='ci/out' -cf - . ) | tar -C "${t}" -xf -
  if [[ -n "$(find "${t}" -type l -print -quit)" ]]; then
    echo "negative_tests: symlink left in copy ${t}; refusing to inject faults" >&2
    exit 1
  fi
  chmod -R u+w "${t}"
  if [[ -n "${LEAD}" && ! -d "${t}/contracts" ]]; then cp -a "${LEAD}" "${t}/contracts"; chmod -R u+w "${t}/contracts"; fi
  printf '%s' "${t}"
}
run() { # run <name> <tree> [args...]
  local name="$1" t="$2"; shift 2
  local rc=0
  KDI1_TREE_ROOT="${t}" KDI1_CI_OUT="${N}/${name}/out" bash "${t}/ci/run_local.sh" "$@" > "${N}/${name}/run.log" 2>&1 || rc=$?
  printf '%s' "${rc}"
}
ev() { grep -m1 -E "$2" "${N}/$1/out/summary.txt" 2>/dev/null | cut -c1-150; }

# N1 MISRA goto
t=$(fresh n1); printf '\nvoid neg_goto(void) { goto end; end: ; }\n' >> "${t}/safety_ctrl/src/safety_ctrl.c"
rc=$(run n1 "${t}" safety_ctrl); echo "N1 | exit != 0 | exit ${rc} | $(ev n1 'safety_ctrl build_host')"
# N2 failing Unity assertion
t=$(fresh n2); sed -i '0,/RUN_TEST(/s//TEST_ASSERT_TRUE_MESSAGE(0, "neg"); RUN_TEST(/' "${t}/safety_ctrl/tests/test_safety_ctrl.c"
rc=$(run n2 "${t}" safety_ctrl); echo "N2 | exit != 0 | exit ${rc} | $(ev n2 'safety_ctrl build_host')"
# N3 -Werror unused variable
t=$(fresh n3); printf '\nvoid neg_unused(void) { int neg_unused_var = 1; }\n' >> "${t}/safety_ctrl/src/safety_ctrl.c"
rc=$(run n3 "${t}" safety_ctrl); echo "N3 | exit != 0 | exit ${rc} | $(ev n3 'safety_ctrl build_host')"
# N4 stale allowlist entry
t=$(fresh n4); echo 'DEV-999 | src/nonexistent.c | misra-c2012-1.1 | 999' >> "${t}/safety_ctrl/scripts/cppcheck_allowlist.txt"
rc=$(run n4 "${t}" safety_ctrl); echo "N4 | exit != 0 | exit ${rc} | $(ev n4 'safety_ctrl FR-12')"
# N5 cppcheck missing
t=$(fresh n5); mkdir -p "${N}/n5/bin"
for f in /usr/bin/* /bin/*; do [[ "$(basename "${f}")" == cppcheck* ]] && continue; ln -sf "${f}" "${N}/n5/bin/$(basename "${f}")" 2>/dev/null; done
rc=0; PATH="${N}/n5/bin" KDI1_TREE_ROOT="${t}" KDI1_CI_OUT="${N}/n5/out" bash "${t}/ci/run_local.sh" safety_ctrl > "${N}/n5/run.log" 2>&1 || rc=$?
echo "N5 | exit != 0 | exit ${rc} | $(ev n5 'tools')"
# N6 tampered manifest
t=$(fresh n6); sed -i '1s/^[0-9a-f]\{64\}/0000000000000000000000000000000000000000000000000000000000000000/' "${t}/ci/contracts.manifest.sha256"
rc=$(run n6 "${t}" --contracts-only); echo "N6 | exit != 0 | exit ${rc} | $(ev n6 'pinned manifest')"
# N7 platform dir present, build_host.sh deleted
t=$(fresh n7); rm -f "${t}/platform/scripts/build_host.sh"
rc=$(run n7 "${t}"); echo "N7 | exit != 0 | exit ${rc} | $(ev n7 '^FAIL \| platform')"
# N8 -fcondition-coverage removed
t=$(fresh n8); sed -i 's/-fcondition-coverage//g' "${t}/safety_ctrl/scripts/build_host.sh"
rc=$(run n8 "${t}" safety_ctrl); echo "N8 | exit != 0 | exit ${rc} | $(ev n8 'safety_ctrl coverage')"
# N9 name not on the list
t=$(fresh n9)
rc=$(run n9 "${t}" bogus_wp); echo "N9 | exit != 0 | exit ${rc} | $(ev n9 'WP selection')"
# N10 tampered wp_list
t=$(fresh n10); echo 'extra_wp' >> "${t}/ci/wp_list.txt"
rc=$(run n10 "${t}"); echo "N10 | exit != 0 | exit ${rc} | $(ev n10 'WP list')"

# N11/N12: sanitizer stage (Lead ask-d55rod). Seed a fault into a COPY of safety_ctrl,
# run its build_host.sh (which calls the shared gate) and require a non-zero exit
# with a sanitizer report.
san_case() { # san_case <name> <prototype> <function text> <call>
  local name="$1" proto="$2" body="$3" call="$4" t d rc=0
  t=$(fresh "${name}")
  d="${t}/safety_ctrl"
  printf '\n%s\n%s\n' "${proto}" "${body}" >> "${d}/src/safety_ctrl.c"
  sed -i "1a ${proto}" "${d}/tests/test_safety_ctrl.c"
  sed -i "s/    UNITY_BEGIN();/    UNITY_BEGIN(); ${call};/" "${d}/tests/test_safety_ctrl.c"
  ( cd /tmp && bash "${d}/scripts/build_host.sh" ) > "${N}/${name}.log" 2>&1 || rc=$?
  echo "${name} | exit != 0 | exit ${rc} | $(grep -m1 -E 'FAIL sanitizer|runtime error|AddressSanitizer' "${N}/${name}.log" | cut -c1-150)"
}
san_case n11 'extern int32_t neg_overflow(void);' 'int32_t neg_overflow(void) { int32_t buf[4] = {0, 0, 0, 0}; int32_t idx = 4; buf[idx] = 1; return buf[0]; }' '(void)neg_overflow()'
san_case n12 'extern int32_t neg_ub(int32_t v);' 'int32_t neg_ub(int32_t v) { return v + 1; }' '(void)neg_ub(2147483647)'

# N13 (WP8-F1): appending a line to hook_defines/safety_ctrl.txt must change the gate fingerprint.
fp_base="$(bash "${CI_DIR}/scripts/kdi1_gate_fingerprint.sh")"
t=$(fresh n13)
printf 'EXTRA_HOOK\n' >> "${t}/ci/hook_defines/safety_ctrl.txt"
fp_mut="$(bash "${t}/ci/scripts/kdi1_gate_fingerprint.sh")"
if [[ -n "${fp_base}" && -n "${fp_mut}" && "${fp_mut}" != "${fp_base}" ]]; then
  echo "N13 | fingerprint changes | changed | PASS | hook_defines/safety_ctrl.txt append changed the gate fingerprint"
else
  echo "N13 | fingerprint changes | unchanged | FAIL | hook_defines/safety_ctrl.txt append left the gate fingerprint unchanged"
fi

# N14 (WP8-F2): an empty coverage variant directory must fail coverage_union.py.
mkdir -p "${N}/n14/empty"
rc=0
python3 "${CI_DIR}/scripts/coverage_union.py" "${N}/n14/empty" > "${N}/n14.log" 2>&1 || rc=$?
echo "N14 | exit != 0 | exit ${rc} | $(head -n1 "${N}/n14.log" | cut -c1-150)"
