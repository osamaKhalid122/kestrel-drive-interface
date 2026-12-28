#!/usr/bin/env bash
set -uo pipefail

# KDI-1 WP6 shared-gate negatives. Each fault is injected into a COPY of the
# service tree (with sibling ci/ and tools/) under a temporary directory.
# Every negative must make scripts/build_host.sh exit 1.
ROOT_DIR="$(cd -P -- "$(dirname -- "$0")/.." && pwd -P)"
KDI1_DIR="$(cd -P -- "${ROOT_DIR}/.." && pwd -P)"
WORK="$(mktemp -d /tmp/wp6_neg.XXXXXX)"
trap 'chmod -R u+w "${WORK}"; rm -rf "${WORK}"' EXIT
fails=0

fresh_copy() {
  local d="${WORK}/$1"
  mkdir -p "${d}"
  cp -a "${ROOT_DIR}" "${d}/service"
  cp -a "${KDI1_DIR}/ci" "${d}/ci"
  cp -a "${KDI1_DIR}/tools" "${d}/tools"
  rm -rf "${d}/service/out_host"
  printf '%s' "${d}"
}

expect_fail() {
  local name="$1" d="$2" rc=0
  ( cd /tmp && bash "${d}/service/scripts/build_host.sh" ) > "${WORK}/${name}.log" 2>&1 || rc=$?
  if [[ "${rc}" -eq 1 ]]; then
    echo "PASS negative ${name}: exit 1"
  else
    echo "FAIL negative ${name}: exit ${rc} (expected 1)"
    fails=$((fails + 1))
  fi
  if [[ -d "${d}/service/out_host" ]]; then
    echo "FAIL negative ${name}: out_host left behind"
    fails=$((fails + 1))
  fi
}

# (a) stale allowlist entry
d="$(fresh_copy a)"
echo "DEV-601 | src/service_port.c | unusedFunction | 99999" >> "${d}/service/scripts/cppcheck_allowlist.txt"
expect_fail a_stale_entry "${d}"

# (b) DEV row missing from deviations.md
d="$(fresh_copy b)"
sed -i '/^| DEV-606 |/d' "${d}/service/docs/deviations.md"
expect_fail b_missing_dev "${d}"

# (c) build without condition coverage
d="$(fresh_copy c)"
sed -i 's/ -fcondition-coverage//' "${d}/service/scripts/build_host.sh"
expect_fail c_no_condition_coverage "${d}"

# (d) mutant: auth_fail_count saturation removed (WP6-02)
d="$(fresh_copy d)"
sed -i 's/if (s_session.auth_fail_count < 0xFFFFFFFFu) {/if (true) {/' "${d}/service/src/service_port.c"
grep -q "if (true) {" "${d}/service/src/service_port.c" || { echo "FAIL negative d: mutant not applied"; fails=$((fails + 1)); }
expect_fail d_mutant_saturation "${d}"

if [[ "${fails}" -eq 0 ]]; then
  echo "WP6 negatives: all passed"
  exit 0
fi
echo "WP6 negatives: ${fails} failure(s)"
exit 1
