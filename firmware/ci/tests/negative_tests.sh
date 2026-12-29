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

NEG_FAILS=0
neg_fail() { NEG_FAILS=$((NEG_FAILS + 1)); }

report_neg() { # report_neg <ID> <name> <rc> <expected FAIL evidence regex>
  local id="$1" name="$2" rc="$3" pattern="$4" evidence verdict=PASS
  evidence=$(ev "${name}" "${pattern}") || true
  if [[ ! "${rc}" =~ ^[0-9]+$ ]] || [[ "${rc}" -eq 0 ]] || [[ -z "${evidence}" ]]; then
    verdict=FAIL
    neg_fail
  fi
  echo "${id} | exit != 0 | exit ${rc} | ${verdict} | ${evidence}"
}

# N1 MISRA goto
t=$(fresh n1); printf '\nvoid neg_goto(void) { goto end; end: ; }\n' >> "${t}/safety_ctrl/src/safety_ctrl.c"
rc=$(run n1 "${t}" safety_ctrl); report_neg N1 n1 "${rc}" '^FAIL \| safety_ctrl build_host\.sh'
# N2 failing Unity assertion
t=$(fresh n2); sed -i '0,/RUN_TEST(/s//TEST_ASSERT_TRUE_MESSAGE(0, "neg"); RUN_TEST(/' "${t}/safety_ctrl/tests/test_safety_ctrl.c"
rc=$(run n2 "${t}" safety_ctrl); report_neg N2 n2 "${rc}" '^FAIL \| safety_ctrl build_host\.sh'
# N3 -Werror unused variable
t=$(fresh n3); printf '\nvoid neg_unused(void) { int neg_unused_var = 1; }\n' >> "${t}/safety_ctrl/src/safety_ctrl.c"
rc=$(run n3 "${t}" safety_ctrl); report_neg N3 n3 "${rc}" '^FAIL \| safety_ctrl build_host\.sh'
# N4 stale allowlist entry
t=$(fresh n4); echo 'DEV-999 | src/nonexistent.c | misra-c2012-1.1 | 999' >> "${t}/safety_ctrl/scripts/cppcheck_allowlist.txt"
rc=$(run n4 "${t}" safety_ctrl); report_neg N4 n4 "${rc}" '^FAIL \| safety_ctrl FR-12 .*DEV-999'
# N5 cppcheck missing
t=$(fresh n5); mkdir -p "${N}/n5/bin"
for f in /usr/bin/* /bin/*; do [[ "$(basename "${f}")" == cppcheck* ]] && continue; ln -sf "${f}" "${N}/n5/bin/$(basename "${f}")" 2>/dev/null; done
rc=0; PATH="${N}/n5/bin" KDI1_TREE_ROOT="${t}" KDI1_CI_OUT="${N}/n5/out" bash "${t}/ci/run_local.sh" safety_ctrl > "${N}/n5/run.log" 2>&1 || rc=$?
report_neg N5 n5 "${rc}" '^FAIL \| tools .*cppcheck not installed'
# N6 tampered manifest
t=$(fresh n6); sed -i '1s/^[0-9a-f]\{64\}/0000000000000000000000000000000000000000000000000000000000000000/' "${t}/ci/contracts.manifest.sha256"
rc=$(run n6 "${t}" --contracts-only); report_neg N6 n6 "${rc}" '^FAIL \| pinned manifest'
# N7 platform dir present, build_host.sh deleted
t=$(fresh n7); rm -f "${t}/platform/scripts/build_host.sh"
rc=$(run n7 "${t}"); report_neg N7 n7 "${rc}" '^FAIL \| platform .*no scripts/build_host\.sh'
# N8 -fcondition-coverage removed
t=$(fresh n8); sed -i 's/-fcondition-coverage//g' "${t}/safety_ctrl/scripts/build_host.sh"
rc=$(run n8 "${t}" safety_ctrl); report_neg N8 n8 "${rc}" '^FAIL \| safety_ctrl coverage'
# N9 name not on the list
t=$(fresh n9)
rc=$(run n9 "${t}" bogus_wp); report_neg N9 n9 "${rc}" '^FAIL \| WP selection'
# N10 tampered wp_list
t=$(fresh n10); echo 'extra_wp' >> "${t}/ci/wp_list.txt"
rc=$(run n10 "${t}"); report_neg N10 n10 "${rc}" '^FAIL \| WP list'

# N11/N12: sanitizer stage (Lead ask-d55rod). Seed a fault into a COPY of safety_ctrl,
# run its build_host.sh (which calls the shared gate) and require a non-zero exit
# with a real sanitizer report, stopping at the shared gate after the sanitizer stage.
san_check() { # san_check <log> <exit code>
  python3 - "$1" "$2" <<'PY'
import re, sys
path, rc = sys.argv[1], sys.argv[2]
def fail(why):
    print(why)
    sys.exit(1)
try:
    code = int(rc)
    lines = open(path, encoding="utf-8", errors="replace").read().splitlines()
except (OSError, ValueError):
    fail("missing or unreadable log or exit code")
if code == 0:
    fail("build_host.sh exited 0")
if code >= 128:
    fail("build_host.sh terminated abnormally")
def find(pattern, start=0):
    for i in range(start, len(lines)):
        if re.search(pattern, lines[i]):
            return i
    return -1
gate = find(r"^=== \[3/5\] ")
if gate < 0:
    stages = [l for l in lines if l.startswith("=== [")]
    fail("did not reach the shared gate; last stage: " + (stages[-1] if stages else "none"))
start = find(r"^sanitizer hook defines:", gate)
end = find(r"^FAIL sanitizer stage \(ASan\+UBSan\)$", gate)
if start < 0 or end < 0 or end <= start:
    fail("sanitizer stage did not report a failure")
if find(r"^PASS sanitizer stage", gate) >= 0:
    fail("sanitizer stage passed")
if find(r"^=== \[[45]/5\] ") >= 0:
    fail("run continued past the shared gate")
summary = find(r"^=== kdi1_wp_gate safety_ctrl: FAIL \([0-9]+\) ===$", end)
if summary < 0:
    fail("shared gate did not finish with FAIL")
report = re.compile(r"(?:\S+:[0-9]+(?::[0-9]+)?: runtime error: \S|ERROR: AddressSanitizer: \S|AddressSanitizer: \S)")
active = False
found = ""
for l in lines[start + 1:end]:
    m = re.match(r"^FAIL sanitizer \S+: exit (-?[0-9]+), ([0-9]+) sanitizer report line\(s\)$", l)
    if m:
        active = int(m.group(2)) > 0
        continue
    if not l.startswith("  "):
        active = False
        continue
    if active and report.search(l):
        found = l.strip()
        break
if not found:
    fail("no UBSan runtime error or AddressSanitizer report from the sanitizer stage")
print(found)
PY
}

san_case() { # san_case <name> <prototype> <function text> <call>
  local name="$1" proto="$2" body="$3" call="$4" t d rc=0 evidence
  t=$(fresh "${name}")
  d="${t}/safety_ctrl"
  printf '\n%s\n%s\n' "${proto}" "${body}" >> "${d}/src/safety_ctrl.c"
  # Insert after the first #include directive, located by content.
  if ! PROTO="${proto}" CALL="${call}" python3 - "${d}/tests/test_safety_ctrl.c" <<'PY'
import os, re, sys
proto, call = os.environ["PROTO"], os.environ["CALL"]
p = sys.argv[1]
lines = open(p, encoding="utf-8").read().splitlines(keepends=True)
inc = next((i for i, l in enumerate(lines) if re.match(r"\s*#\s*include\s", l)), None)
if inc is None:
    sys.exit("negative_tests: no #include in " + p)
if not lines[inc].endswith("\n"):
    lines[inc] += "\n"
lines.insert(inc + 1, proto + "\n")
calls = 0
for i, l in enumerate(lines):
    if "    UNITY_BEGIN();" in l:
        lines[i] = l.replace("    UNITY_BEGIN();", "    UNITY_BEGIN(); " + call + ";", 1)
        calls += 1
if calls != 1:
    sys.exit("negative_tests: expected one UNITY_BEGIN(); in " + p)
with open(p, "w", encoding="utf-8") as f:
    f.writelines(lines)
PY
  then
    neg_fail
    echo "${name} | sanitizer report and sanitizer-stage stop | not run | FAIL | could not inject fault"
    return 0
  fi
  ( cd /tmp && bash "${d}/scripts/build_host.sh" ) > "${N}/${name}.log" 2>&1 || rc=$?
  if evidence=$(san_check "${N}/${name}.log" "${rc}"); then
    echo "${name} | sanitizer report and sanitizer-stage stop | exit ${rc} | PASS | [3/5] sanitizer stage | ${evidence}"
  else
    neg_fail
    echo "${name} | sanitizer report and sanitizer-stage stop | exit ${rc} | FAIL | ${evidence}"
  fi
}
# N11 (BL-SAN): the index is the element count of the same array, checked by a
# _Static_assert. The only fault is one write just past the end of buf.
san_case n11 'extern int32_t neg_overflow(void);' 'int32_t neg_overflow(void) { int32_t buf[4] = {0, 0, 0, 0}; _Static_assert((sizeof(buf) / sizeof(buf[0])) == 4u, "neg_overflow bound"); volatile uint32_t idx = (uint32_t)(sizeof(buf) / sizeof(buf[0])); buf[idx] = 1; return buf[0]; }' '(void)neg_overflow()'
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
  neg_fail
fi

# N14 (WP8-F2): an empty coverage variant directory must fail coverage_union.py.
mkdir -p "${N}/n14/empty"
rc=0
python3 "${CI_DIR}/scripts/coverage_union.py" "${N}/n14/empty" > "${N}/n14.log" 2>&1 || rc=$?
if [[ "${rc}" -ne 0 ]] && grep -q 'FAIL no .gcda coverage files' "${N}/n14.log"; then
  echo "N14 | exit != 0 | exit ${rc} | PASS | $(head -n1 "${N}/n14.log" | cut -c1-150)"
else
  neg_fail
  echo "N14 | exit != 0 | exit ${rc} | FAIL | $(head -n1 "${N}/n14.log" | cut -c1-150)"
fi

echo "Negative tests: ${NEG_FAILS} failed"
if [[ "${NEG_FAILS}" -ne 0 ]]; then exit 1; fi
exit 0
