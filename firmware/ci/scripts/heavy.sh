#!/usr/bin/env bash
# Serialises heavy jobs (full Cortex-M7 builds, exhaustive cppcheck) across
# parallel KDI-1 work packages. Host unit tests must NOT use this wrapper.
# Usage: tools/heavy.sh <command> [args...]
# Re-entrant: a nested call from inside a command already holding the lock
# runs directly (KDI1_HEAVY_LOCK_HELD is inherited), so wrapping a script that
# itself calls heavy.sh can no longer self-deadlock.
set -euo pipefail
here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd -P)"
lock="${here}/heavy.lock"
if [ "${KDI1_HEAVY_LOCK_HELD:-0}" = "1" ]; then
    exec "$@"
fi
export KDI1_HEAVY_LOCK_HELD=1
exec flock --verbose "${lock}" "$@"
