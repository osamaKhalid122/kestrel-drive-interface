#!/usr/bin/env bash
# Unit tests for scripts/check_cppcheck_allowlist.py (FR-12).
set -euo pipefail
HERE="$(cd -P -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd -P)"
CI_DIR="$(cd -P -- "${HERE}/.." && pwd -P)"
CHK="${CI_DIR}/scripts/check_cppcheck_allowlist.py"
T="${CI_DIR}/out/selftest/fr12"
rm -rf "${T}"; mkdir -p "${T}/src" "${T}/docs"
for i in $(seq 1 25); do echo "/* line ${i} */ int v_${i};" >> "${T}/src/a.c"; echo "int w_${i};" >> "${T}/src/b.c"; done
printf "static void foo(void) {}\n#define BAR 1\n" >> "${T}/src/a.c"; echo "int x;" >> "${T}/src/b.c"
printf 'DEV-001 x
DEV-002 x
DEV-003 x
DEV-004 x
' > "${T}/docs/deviations.md"
CHK_ARGS=(--deviations "${T}/docs/deviations.md")
pass=0; fail=0
expect() { # expect <want_rc> <label> -- cmd...
  local want="$1" label="$2"; shift 3
  local rc=0
  "$@" > "${T}/last.log" 2>&1 || rc=$?
  if [[ "${rc}" -eq "${want}" ]]; then pass=$((pass + 1)); echo "PASS ${label} (rc=${rc})"
  else fail=$((fail + 1)); echo "FAIL ${label}: want rc=${want}, got ${rc}"; cat "${T}/last.log"; fi
}
cat > "${T}/report.txt" <<'R'
src/a.c:10:3: style: Function 'foo' should have static linkage [staticFunction]
src/a.c:20:1: style: The macro 'BAR' is not used [misra-c2012-2.5]
src/b.c:5:9: style: Unused variable 'x' [unusedVariable]
R
printf 'DEV-001 | src/a.c | staticFunction | 10\nDEV-002 | src/a.c | misra-c2012-2.5 | 20\nDEV-003 | src/b.c | unusedVariable | 5\n' > "${T}/good.txt"
expect 0 "exact file+rule+line entries pass" -- python3 "${CHK}" "${CHK_ARGS[@]}" --allowlist "${T}/good.txt" --root "${T}" "${T}/report.txt"

printf 'DEV-001 | src/a.c | staticFunction | 10\nDEV-002 | src/a.c | misra-c2012-2.5 | 20\n' > "${T}/undoc.txt"
expect 1 "undocumented finding fails" -- python3 "${CHK}" "${CHK_ARGS[@]}" --allowlist "${T}/undoc.txt" --root "${T}" "${T}/report.txt"

printf 'DEV-001 | src/a.c | staticFunction | 10\nDEV-002 | src/a.c | misra-c2012-2.5 | 20\nDEV-003 | src/b.c | unusedVariable | 5\nDEV-004 | src/b.c | unusedVariable | 6\n' > "${T}/stale.txt"
expect 1 "stale entry (wrong line) fails" -- python3 "${CHK}" "${CHK_ARGS[@]}" --allowlist "${T}/stale.txt" --root "${T}" "${T}/report.txt"
grep -q 'stale allowlist entry' "${T}/last.log" && echo "PASS stale message present" && pass=$((pass + 1)) || { echo "FAIL stale message missing"; fail=$((fail + 1)); }

printf 'DEV-001 | src/a.c | staticFunction | 11\nDEV-002 | src/a.c | misra-c2012-2.5 | 20\nDEV-003 | src/b.c | unusedVariable | 5\n' > "${T}/wrongline.txt"
expect 1 "line-keyed entry on wrong line does not match" -- python3 "${CHK}" "${CHK_ARGS[@]}" --allowlist "${T}/wrongline.txt" --root "${T}" "${T}/report.txt"

printf 'DEV-001 | src/*.c | staticFunction | 10\n' > "${T}/glob.txt"
expect 1 "file wildcard rejected" -- python3 "${CHK}" "${CHK_ARGS[@]}" --allowlist "${T}/glob.txt" --format-only
printf 'DEV-001 | src/a.c | static.* | 10\n' > "${T}/regex.txt"
expect 1 "regex rule rejected" -- python3 "${CHK}" "${CHK_ARGS[@]}" --allowlist "${T}/regex.txt" --format-only
printf 'DEV-001 | src/a.c\n' > "${T}/fileonly.txt"
expect 1 "file-only entry rejected" -- python3 "${CHK}" "${CHK_ARGS[@]}" --allowlist "${T}/fileonly.txt" --format-only
printf 'XXX-001 | src/a.c | staticFunction | 10\n' > "${T}/baddev.txt"
expect 1 "non DEV-ID rejected" -- python3 "${CHK}" "${CHK_ARGS[@]}" --allowlist "${T}/baddev.txt" --format-only

printf 'DEV-001 | src/a.c | staticFunction\nDEV-002 | src/a.c | misra-c2012-2.5\nDEV-003 | src/b.c | unusedVariable\n' > "${T}/lineless.txt"
expect 1 "line-less entries fail (FR-12 strict for every WP)" -- python3 "${CHK}" "${CHK_ARGS[@]}" --allowlist "${T}/lineless.txt" --root "${T}" "${T}/report.txt"
grep -q '^FAIL FR-12' "${T}/last.log" && echo "PASS line-less entries reported as FAIL" && pass=$((pass + 1)) || { echo "FAIL line-less FAIL line missing"; fail=$((fail + 1)); }
expect 1 "line-less entries fail with --strict-fr12" -- python3 "${CHK}" "${CHK_ARGS[@]}" --allowlist "${T}/lineless.txt" --root "${T}" --strict-fr12 "${T}/report.txt"

printf 'DEV-001 | src/a.c | staticFunction | foo\nDEV-002 | src/a.c | misra-c2012-2.5 | BAR\nDEV-003 | src/b.c | unusedVariable | x\n' > "${T}/symbol.txt"
expect 0 "symbol-keyed entries match message symbol" -- python3 "${CHK}" "${CHK_ARGS[@]}" --allowlist "${T}/symbol.txt" --root "${T}" "${T}/report.txt"

echo 'src/a.c:1:1: error: something bad [syntaxError]' > "${T}/err.txt"
printf 'DEV-001 | src/a.c | syntaxError | 1\n' > "${T}/erral.txt"
expect 1 "cppcheck error is never allowlisted" -- python3 "${CHK}" "${CHK_ARGS[@]}" --allowlist "${T}/erral.txt" --root "${T}" "${T}/err.txt"

# absolute path in report is made relative to --root
printf '%s/src/a.c:10:3: style: Function ' "${T}" > "${T}/abs.txt"
printf "Function 'foo' should have static linkage [staticFunction]\n" >> "${T}/abs.txt"
sed -i "s|Function Function|Function|" "${T}/abs.txt"
printf 'DEV-001 | src/a.c | staticFunction | 10\n' > "${T}/one.txt"
expect 0 "absolute finding path resolved against --root" -- python3 "${CHK}" "${CHK_ARGS[@]}" --allowlist "${T}/one.txt" --root "${T}" "${T}/abs.txt"

# informational cppcheck lines are not findings and cannot satisfy entries
cp "${T}/report.txt" "${T}/report_info.txt"
echo 'nofile:0:0: information: Active checkers: 173/592 [checkersReport]' >> "${T}/report_info.txt"
rc=0; python3 "${CHK}" --allowlist "${T}/good.txt" --root "${T}" "${CHK_ARGS[@]}" "${T}/report_info.txt" > "${T}/info.log" 2>&1 || rc=$?
if [[ "${rc}" -eq 0 ]] && grep -q 'SUMMARY: 3 documented, 0 undocumented, 0 stale entries, 3 findings, 1 information' "${T}/info.log"; then
  pass=$((pass + 1)); echo "PASS checkersReport information line excluded from findings total (rc=${rc})"
else fail=$((fail + 1)); echo "FAIL information line counted as finding (rc=${rc})"; cat "${T}/info.log"; fi
printf 'DEV-001 | src/a.c | staticFunction | 10
DEV-002 | src/a.c | misra-c2012-2.5 | 20
DEV-003 | src/b.c | unusedVariable | 5
DEV-004 | nofile | checkersReport | 0
' > "${T}/nofile.txt"
rc=0; python3 "${CHK}" --allowlist "${T}/nofile.txt" --root "${T}" "${CHK_ARGS[@]}" "${T}/report_info.txt" > "${T}/nofile.log" 2>&1 || rc=$?
if [[ "${rc}" -ne 0 ]]; then pass=$((pass + 1)); echo "PASS nofile/checkersReport allowlist entry rejected (rc=${rc})"
else fail=$((fail + 1)); echo "FAIL nofile entry accepted"; cat "${T}/nofile.log"; fi

# DEV id missing from deviations.md fails; nonexistent file fails
printf 'DEV-001 x
' > "${T}/docs/dev_partial.md"
expect 1 "DEV-ID absent from deviations.md fails" -- python3 "${CHK}" --allowlist "${T}/good.txt" --root "${T}" --deviations "${T}/docs/dev_partial.md" "${T}/report.txt"
printf 'DEV-001 | src/a.c | staticFunction | 10
DEV-002 | src/a.c | misra-c2012-2.5 | 20
DEV-003 | src/b.c | unusedVariable | 5
DEV-004 | src/nonexistent.c | misra-c2012-1.1 | 999
' > "${T}/n4.txt"
expect 1 "N4 stale entry on nonexistent file fails" -- python3 "${CHK}" --allowlist "${T}/n4.txt" --root "${T}" "${CHK_ARGS[@]}" "${T}/report.txt"

echo "FR-12 checker tests: ${pass} passed, ${fail} failed"
[[ "${fail}" -eq 0 ]]
