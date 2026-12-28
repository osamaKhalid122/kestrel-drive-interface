#!/usr/bin/env bash
# Kestrel Drive Interface (KDI-1) - WP8 self-test gate.
# Runs from any cwd. Exit non-zero on any failure.
set -uo pipefail
CI_DIR="$(cd -P -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd -P)"
cd "${CI_DIR}" || exit 1
rc=0
echo "=== [1/6] shell syntax + shellcheck (every ci/**/*.sh) ==="
mapfile -t SH_FILES < <(find . -path ./out -prune -o -type f -name '*.sh' -print | LC_ALL=C sort)
if [[ "${#SH_FILES[@]}" -eq 0 ]]; then
  echo "ERROR: no shell scripts found under ci/" >&2; rc=1
fi
for f in "${SH_FILES[@]}"; do
  bash -n "${f}" || rc=1
done
if command -v shellcheck >/dev/null 2>&1; then
  if [[ "${#SH_FILES[@]}" -gt 0 ]]; then
    shellcheck -S warning "${SH_FILES[@]}" || rc=1
  fi
  if [[ "${rc}" -eq 0 ]]; then echo "shellcheck: clean (${#SH_FILES[@]} scripts)"; fi
else
  echo "ERROR: shellcheck not installed" >&2; rc=1
fi

echo "=== [2/6] workflow YAML (yamllint) ==="
if command -v yamllint >/dev/null 2>&1; then
  yamllint .github/workflows/firmware-ci.yml || rc=1
  echo "yamllint: clean"
else
  echo "ERROR: yamllint not installed" >&2; rc=1
fi

echo "=== [3/6] FR-12 checker unit tests ==="
bash tests/test_fr12_checker.sh || rc=1

echo "=== [4/6] runner policy tests (KC-13 SKIP, absent WP, strict FR-12 default) + shared WP gate ==="
bash tests/test_runner_policies.sh || rc=1
bash tests/test_wp_gate.sh || rc=1

echo "=== [5/6] pinned contracts manifest ==="
KDI1_DIR="$(cd -P -- "${CI_DIR}/.." && pwd -P)"
FW_DIR="$(cd -P -- "${CI_DIR}/../../.." && pwd -P)"
CONTRACTS=""
for c in "${KDI1_DIR}/contracts" "${FW_DIR}/lead/kdi1/contracts" "${KDI1_DIR}/../firmware/contracts"; do
  if [[ -f "${c}/check.sh" ]]; then CONTRACTS="$(cd -P -- "${c}" && pwd -P)"; break; fi
done
if [[ -z "${CONTRACTS}" ]]; then
  echo "ERROR: contract pack not found" >&2; rc=1
else
  mkdir -p out/selftest
  python3 scripts/check_contracts_manifest.py --manifest contracts.manifest.sha256 --pack "${CONTRACTS}" --wp-root "${KDI1_DIR}" | tee out/selftest/contract_manifest.log || rc=1
fi

echo "=== [6/6] superbuild CMake syntax (configure only, host) ==="
rm -rf out/selftest/super
if cmake -S cmake -B out/selftest/super -G Ninja > out/selftest/super_configure.log 2>&1; then
  echo "superbuild configure: OK"
else
  echo "ERROR: superbuild configure failed" >&2; rc=1
fi

if [[ "${rc}" -ne 0 ]]; then echo "WP8 self-test: FAIL"; exit 1; fi
echo "WP8 self-test: PASS"
