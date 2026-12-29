# KDI-1 WP8 - deviation records (DEV-8xx)

WP8 delivers scripts, CMake and YAML only; no C sources. No MISRA C:2012 or CERT C deviations are claimed.

| ID | Rule | Location | Rationale | Risk |
|---|---|---|---|---|
| - | - | - | none | - |

Process notes (not code deviations):
- scripts/with_build_lock.sh skipped per Lead; ../tools/heavy.sh is used instead. When ../tools/heavy.sh is absent, run_local.sh and scripts/superbuild.sh fall back to the bundled ci/scripts/heavy.sh. The shared helper scripts/kdi1_heavy_select.sh checks the bundled copy against its pinned sha256 and requires it to be executable; a mismatch fails closed.
- "Do not wrap a whole build_host.sh in heavy.sh" is a documented rule only; heavy.sh is re-entrant.
