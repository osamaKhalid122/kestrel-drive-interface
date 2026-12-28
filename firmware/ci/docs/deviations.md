# KDI-1 WP8 - deviation records (DEV-8xx)

WP8 delivers scripts, CMake and YAML only; no C sources. No MISRA C:2012 or CERT C deviations are claimed.

| ID | Rule | Location | Rationale | Risk |
|---|---|---|---|---|
| - | - | - | none | - |

Process notes (not code deviations):
- scripts/with_build_lock.sh skipped per Lead; tools/heavy.sh is used instead.
- "Do not wrap a whole build_host.sh in heavy.sh" is a documented rule only; heavy.sh is re-entrant.
