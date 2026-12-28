# Hook-define declarations for the shared gate negative-compile stage

`<wp>.txt` lists the test-hook / host-test defines of that WP, one per line.
Lines starting with `#` are comments. The gate also unions any
`TEST_HOOK_DEFINES=(...)` array declared in that WP's `scripts/build_host.sh`.

For each define:
- production TUs (`src/**/*.c` except `src/stubs`) are compiled for Cortex-M7
  with `-DBUILD_PROFILE_RELEASE -D<define>`. At least one must be rejected by
  an `#error` guard.
- every host-stub and test TU the WP owns (`src/stubs/*.c`, `tests/**/*.c`,
  and other host-only `*.c` outside `src/`, `contracts/` and vendored Unity)
  must itself be rejected by an `#error` guard. A successful compile of any
  such TU fails the gate.

`PLATFORM_IWDG_DEBUG_FREEZE` is a debug-freeze option, not a test-hook define,
and is not listed here. A missing `<wp>.txt` fails the gate.
