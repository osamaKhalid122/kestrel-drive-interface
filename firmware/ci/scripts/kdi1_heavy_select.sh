#!/usr/bin/env bash
# Shared selection of the heavy-job wrapper, used by run_local.sh and superbuild.sh.
# Usage: kdi1_heavy_select.sh <kdi1_dir> <ci_dir>
# Prefer ../tools/heavy.sh; if it is absent or not executable, use the bundled
# ci/scripts/heavy.sh after checking its pinned sha256 and executable bit.
# Prints one line: "<shared|bundle> <path>" on success, "<none|bundle-error> <message>" on failure.
set -uo pipefail
if [[ $# -ne 2 ]]; then
  echo "usage: kdi1_heavy_select.sh <kdi1_dir> <ci_dir>" >&2
  exit 2
fi
kdi1="$1"
ci="$2"
bundled="$ci/scripts/heavy.sh"
pinned="c64e7a3caf48877b346542cd0c7025c235411808990b25d1d39bc3c27622917a"

if [[ -x "$kdi1/tools/heavy.sh" ]]; then
  printf 'shared %s\n' "$kdi1/tools/heavy.sh"
  exit 0
fi
if [[ ! -f "$bundled" ]]; then
  printf 'none %s\n' "shared heavy-job wrapper missing (../tools/heavy.sh and bundled ci/scripts/heavy.sh)"
  exit 1
fi
actual="$(sha256sum "$bundled" | cut -d' ' -f1)" || actual=""
if [[ "$actual" != "$pinned" ]]; then
  printf 'bundle-error %s\n' "bundled ci/scripts/heavy.sh differs from its pinned sha256"
  exit 1
fi
if [[ ! -x "$bundled" ]]; then
  printf 'bundle-error %s\n' "bundled ci/scripts/heavy.sh is not executable"
  exit 1
fi
printf 'bundle %s\n' "$bundled"
exit 0
