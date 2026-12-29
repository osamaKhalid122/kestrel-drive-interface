#!/usr/bin/env bash
# WP8 self-tests for runner policy:
#  - KC-13: a contracts check reporting SKIP > 0 fails, even if it exits 0.
#  - An absent WP folder is "not present on this branch" (NOTE), not a failure,
#    and is distinct from a tool SKIP.
#  - FR-12 strict is unconditional for every WP.
# Uses fixture trees under ci/out/selftest only.
set -euo pipefail
HERE="$(cd -P -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd -P)"
CI_DIR="$(cd -P -- "${HERE}/.." && pwd -P)"
REAL_KDI1="$(cd -P -- "${CI_DIR}/.." && pwd -P)"
FW="$(cd -P -- "${REAL_KDI1}/../.." && pwd -P)"
LEAD_CONTRACTS=""
for c in "${REAL_KDI1}/contracts" "${FW}/lead/kdi1/contracts"; do
  [[ -f "${c}/check.sh" ]] && LEAD_CONTRACTS="${c}" && break
done
T="${CI_DIR}/out/selftest/policy"
rm -rf "${T}"; mkdir -p "${T}"
pass=0; fail=0
ok()  { pass=$((pass + 1)); echo "PASS $1"; }
bad() { fail=$((fail + 1)); echo "FAIL $1"; }

make_tree() { # make_tree <dir> ; fixture root with tools + contracts + stub WP gates
  local root="$1"
  mkdir -p "${root}/tools" "${root}/contracts"
  if [[ -f "${REAL_KDI1}/tools/heavy.sh" ]]; then
    cp -p "${REAL_KDI1}/tools/heavy.sh" "${root}/tools/heavy.sh"
  else
    cp -p "${CI_DIR}/scripts/heavy.sh" "${root}/tools/heavy.sh"
  fi
  cp -a "${LEAD_CONTRACTS}/." "${root}/contracts/"
  chmod -R u+w "${root}/contracts"
}
stub_wp() { # stub_wp <root> <wp> <allowlist-line>
  mkdir -p "$1/$2/scripts"
  printf '#!/usr/bin/env bash\nexit 0\n' > "$1/$2/scripts/build_host.sh"
  printf '%s\n' "$3" > "$1/$2/scripts/cppcheck_allowlist.txt"
  mkdir -p "$1/$2/docs" "$1/$2/src"
  printf 'int a;\nint b;\nint c;\nint d;\n' > "$1/$2/src/a.c"
  printf 'int a;\nint b;\nint c;\nint d;\n' > "$1/$2/src/b.c"
  printf 'DEV-001 fixture\nDEV-101 fixture\n' > "$1/$2/docs/deviations.md"
}

# ---- KC-13: SKIP detection -------------------------------------------------
S="${T}/skip"; make_tree "${S}"
stub_wp "${S}" safety_ctrl 'DEV-001 | src/a.c | staticFunction'
# Fixture check.sh that reports a skipped tool but exits 0 (worst case).
cat > "${S}/contracts/check.sh" <<'C'
#!/usr/bin/env bash
echo "[check] SKIP: clang-tidy not installed"
echo "[check] SUMMARY: PASS=9 SKIP=1"
exit 0
C
rc=0
KDI1_CI_OUT="${T}/ciout_${S##*/}" KDI1_TREE_ROOT="${S}" bash "${CI_DIR}/run_local.sh" --contracts-only > "${T}/skip.log" 2>&1 || rc=$?
if [[ "${rc}" -ne 0 ]] && grep -q 'FAIL | contracts .*KC-13' "${T}/ciout_${S##*/}/summary.txt"; then
  ok "KC-13: SKIP>0 with exit 0 fails the contracts gate"
else
  bad "KC-13: SKIP>0 was not failed (rc=${rc})"; cat "${T}/ciout_${S##*/}/summary.txt"
fi

# Real check.sh with a tool hidden from PATH must SKIP and exit non-zero.
mkdir -p "${T}/noclang"
mkdir -p "${T}/noclang"
for f in /usr/bin/* /bin/*; do
  [[ "$(basename "${f}")" == clang-tidy* ]] && continue
  ln -sf "${f}" "${T}/noclang/$(basename "${f}")" 2>/dev/null || :
done
rc=0
( cd "${LEAD_CONTRACTS}" && PATH="${T}/noclang" TMPDIR="${T}" bash ./check.sh ) > "${T}/real_skip.log" 2>&1 || rc=$?
if [[ "${rc}" -ne 0 ]] && grep -q 'SKIP' "${T}/real_skip.log"; then
  ok "KC-13: Lead check.sh with clang-tidy missing reports SKIP and exits ${rc}"
else
  bad "KC-13: Lead check.sh did not fail on SKIP (rc=${rc})"; cat "${T}/real_skip.log"
fi

# ---- absent WP vs SKIP -----------------------------------------------------
A="${T}/absent"; make_tree "${A}"
stub_wp "${A}" safety_ctrl 'DEV-001 | src/a.c | staticFunction'
stub_wp "${A}" platform 'DEV-101 | src/b.c | staticFunction | 3'
rc=0
KDI1_CI_OUT="${T}/ciout_${A##*/}" KDI1_TREE_ROOT="${A}" bash "${CI_DIR}/run_local.sh" > "${T}/absent.log" 2>&1 || rc=$?
if grep -q 'NOTE | WP discovery .*ABSENT (not present on this branch): vbat can_inv eth_net service supervision' "${T}/ciout_${A##*/}/summary.txt"; then
  ok "absent WP folders are listed as not present on this branch"
else
  bad "absent WP folders not listed"; cat "${T}/ciout_${A##*/}/summary.txt"
fi
if ! grep -q 'FAIL | WP discovery' "${T}/ciout_${A##*/}/summary.txt" && ! grep -Eq 'FAIL \| (vbat|can_inv|eth_net|service|supervision)' "${T}/ciout_${S##*/}/summary.txt"; then
  ok "absent WP folders do not fail the run"
else
  bad "absent WP folder caused a FAIL"; cat "${T}/ciout_${A##*/}/summary.txt"
fi
if grep -q 'PASS | contracts .*SKIP=0' "${T}/ciout_${A##*/}/summary.txt"; then
  ok "absent WP is distinct from tool SKIP (contracts check ran, SKIP=0)"
else
  bad "contracts check line missing"; cat "${T}/ciout_${A##*/}/summary.txt"
fi

# ---- FR-12 strict for every WP ---------------------------------------------
F="${T}/fr12"; make_tree "${F}"
stub_wp "${F}" safety_ctrl 'DEV-001 | src/a.c | staticFunction'
stub_wp "${F}" platform 'DEV-101 | src/b.c | staticFunction'
rc=0
KDI1_CI_OUT="${T}/ciout_${F##*/}" KDI1_TREE_ROOT="${F}" bash "${CI_DIR}/run_local.sh" safety_ctrl platform > "${T}/fr12.log" 2>&1 || rc=$?
if grep -q 'FAIL | safety_ctrl FR-12' "${T}/ciout_${F##*/}/summary.txt" && [[ "${rc}" -ne 0 ]]; then
  ok "safety_ctrl line-less allowlist fails (FR-12 strict for every WP)"
else
  bad "safety_ctrl line-less allowlist did not fail"; grep FR-12 "${T}/ciout_${F##*/}/summary.txt"
fi
if grep -q 'FAIL | platform FR-12' "${T}/ciout_${F##*/}/summary.txt" && [[ "${rc}" -ne 0 ]]; then
  ok "platform line-less allowlist fails by default (strict FR-12)"
else
  bad "platform line-less allowlist did not fail by default"; grep FR-12 "${T}/ciout_${F##*/}/summary.txt"
fi

# ---- WP8-F2: coverage union fail-closed through run_local.sh -----------------
# A stub WP writes coverage objects into its own out_host.
emit_cov() { # emit_cov <wpdir> <variant-subdir> <src-rel>
  local d="$1" sub="$2" rel="$3"
  mkdir -p "${d}/out_host/${sub}" "$(dirname "${d}/${rel}")" "${d}/tests"
  cat > "${d}/${rel}" <<'C'
#include <stdint.h>
int32_t cov_fn(int32_t v)
{
    if (v > 0) { return 1; }
    return 0;
}
C
  gcc -std=c11 -O0 --coverage -fcondition-coverage -c "${d}/${rel}" -o "${d}/out_host/${sub}/$(basename "${rel}" .c).o"
  if [[ "${rel}" == src/* ]]; then
    printf 'int cov_fn(int); int main(void) { (void)cov_fn(1); (void)cov_fn(-1); return 0; }\n' > "${d}/tests/cov_main.c"
  else
    printf 'int cov_fn(int); int main(void) { return cov_fn(1); }\n' > "${d}/tests/cov_main.c"
  fi
  gcc -std=c11 --coverage "${d}/tests/cov_main.c" "${d}/out_host/${sub}/$(basename "${rel}" .c).o" -o "${d}/out_host/${sub}/run"
  "${d}/out_host/${sub}/run" >/dev/null
}

cov_tree() { # cov_tree <root> <mode: stubonly|mixed>
  local root="$1" mode="$2"
  make_tree "${root}"
  stub_wp "${root}" safety_ctrl 'DEV-001 | src/a.c | staticFunction | 1'
  {
    printf '#!/usr/bin/env bash\nset -euo pipefail\n'
    printf 'here="$(cd -P -- "$(dirname -- "$0")/.." && pwd -P)"\n'
    declare -f emit_cov
    if [[ "${mode}" == "stubonly" ]]; then
      printf 'emit_cov "${here}" cov_test tests/fake_adc_hw.c\n'
    else
      printf 'emit_cov "${here}" cov_prod src/prod.c\n'
      printf 'emit_cov "${here}" cov_test tests/fake_adc_hw.c\n'
    fi
    printf 'exit 0\n'
  } > "${root}/safety_ctrl/scripts/build_host.sh"
}

C1="${T}/cov_stubonly"; cov_tree "${C1}" stubonly
rc=0
KDI1_CI_OUT="${T}/ciout_cov_stubonly" KDI1_TREE_ROOT="${C1}" bash "${CI_DIR}/run_local.sh" --skip-contracts safety_ctrl > "${T}/cov_stubonly.log" 2>&1 || rc=$?
if [[ "${rc}" -ne 0 ]] && grep -q 'FAIL | safety_ctrl coverage .*only test/stub coverage objects and no variant' "${T}/ciout_cov_stubonly/summary.txt"; then
  ok "WP8-F2: single test/stub-only coverage variant fails closed"
else
  bad "WP8-F2: single test/stub-only coverage variant was not failed (rc=${rc})"; cat "${T}/ciout_cov_stubonly/summary.txt" || true
fi

C2="${T}/cov_mixed"; cov_tree "${C2}" mixed
rc=0
KDI1_CI_OUT="${T}/ciout_cov_mixed" KDI1_TREE_ROOT="${C2}" bash "${CI_DIR}/run_local.sh" --skip-contracts safety_ctrl > "${T}/cov_mixed.log" 2>&1 || rc=$?
if grep -q 'PASS | safety_ctrl coverage out_host_cov_prod' "${T}/ciout_cov_mixed/summary.txt" && grep -q 'NOTE | safety_ctrl coverage out_host_cov_test' "${T}/ciout_cov_mixed/summary.txt" && ! grep -q 'FAIL | safety_ctrl coverage' "${T}/ciout_cov_mixed/summary.txt"; then
  ok "WP8-F2: test/stub-only variant is a NOTE when another variant reported production modules"
else
  bad "WP8-F2: mixed coverage variants not classified as expected (rc=${rc})"; grep coverage "${T}/ciout_cov_mixed/summary.txt" || true
fi

echo "Runner policy tests: ${pass} passed, ${fail} failed"
[[ "${fail}" -eq 0 ]]
