#!/usr/bin/env bash
# Print the WP8 gate fingerprint: sha256 of the sorted per-file sha256 list of
# every file under ci/scripts/ (excluding __pycache__), every file under
# ci/hook_defines/ (RELEASE-hook and sanitizer gate inputs, WP8-F1), plus
# ci/run_local.sh, ci/docker/Dockerfile and ci/.github/workflows/firmware-ci.yml.
# Paths in the per-file list are relative to ci/, so a copied ci/ has the same fingerprint.
# Fails closed if ci/hook_defines/ is missing.
set -euo pipefail
here="$(cd -P -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd -P)"
ci="$(cd -P -- "${here}/.." && pwd -P)"
cd -- "${ci}"
if [[ ! -d hook_defines ]]; then
  echo "kdi1_gate_fingerprint: ci/hook_defines/ missing" >&2
  exit 1
fi
{
  find scripts -type f ! -path '*/__pycache__/*' -print
  find hook_defines -type f -print
  printf '%s\n' run_local.sh docker/Dockerfile .github/workflows/firmware-ci.yml
} | LC_ALL=C sort | while IFS= read -r f; do
  sha256sum -- "${f}"
done | sha256sum | awk '{print $1}'
