# KDI-1 WP8 Test & CI - design note (Rev 2, Phase A + Phase B)

Product: Kestrel Drive Interface (KDI-1). Owner WP: WP8. Status: Phase B.
References: WP8 brief; architecture v1.5 sections 17, 18, 19, 20, 21, 23 (D2, D10); contract pack README.

## 1. Scope delivered in Phase A
| Item | File | Status |
|---|---|---|
| Pinned CI image | docker/Dockerfile | written; image build UNVERIFIED (Docker client present, daemon not running; no daemon installed) |
| GitHub Actions workflow | .github/workflows/firmware-ci.yml | written; yamllint 1.37.1 clean (default profile); not executed on GitHub |
| Local runner, same gates, no Docker | run_local.sh | written and run |


## 1a. Phase B additions
| Item | File | Notes |
|---|---|---|
| Pinned contracts manifest | contracts.manifest.sha256, contracts.manifest.version | contracts v1.2 frozen baseline, 17 entries; contracts.tar sha256 a32f96700fa0a01081f5f6c9f0cc5b14b39bdef15955339cbfb064a856bde187. Re-pinning = replace contracts.manifest.sha256. |
| Manifest checker | scripts/check_contracts_manifest.py | pack vs pinned manifest (missing, differing, unlisted fail); each WP contracts/ copy vs pinned manifest for the files it vendors; stale contract-named file fails. |
| FR-12 checker | scripts/check_cppcheck_allowlist.py | fixed-string file+rule+line/symbol; rejects regex, wildcards, file-only entries; fails undocumented findings and stale entries. Line-less entries fail for every WP. FR-12 is strict for every WP. |
| FR-12 unit tests | tests/test_fr12_checker.sh | 15 cases |
| Runner policy tests | tests/test_runner_policies.sh | KC-13 SKIP>0 fails; absent WP listed and not failed, distinct from SKIP; strict FR-12 default. Uses fixture trees and its own output dir (KDI1_CI_OUT) so it never overwrites a real run. |
| Superbuild | cmake/CMakeLists.txt, cmake/arm-none-eabi-m7.cmake, scripts/superbuild.sh | host + M7, REV_D 0/1, RELEASE; M7 passes -DPLATFORM_TARGET_STM32H7=ON so the platform target image links; writes stack-usage summaries and collects .map files into out/super/reports. |
| Qualification plan | docs/qualification_plan.md | ISO 26262-8 clause 12 / TCL skeleton (D2) |
| WP8 self-test | scripts/build_host.sh | shellcheck, yamllint, FR-12 tests, policy tests, pinned manifest, superbuild configure |
| Deviations | docs/deviations.md | DEV-8xx |

Locking: scripts/with_build_lock.sh is not provided (Lead: use tools/heavy.sh). heavy.sh is re-entrant through KDI1_HEAVY_LOCK_HELD. Rule (documented only, not enforced): a WP must not wrap its whole build_host.sh in heavy.sh; wrap only the heavy steps.

Repo flow (Lead ruling): the integration and docs feature branches are dropped. main holds rev D, docs, contracts v1.2 and WP2/WP2.1. Each WP branches from main and is PR-merged into main after a Review PASS, so every CI branch is main plus one WP. The workflow triggers on push and pull_request to main (paths firmware/** and the workflow file) and on workflow_dispatch. A WP folder absent from the branch is listed as "not present on this branch" and does not fail; a tool SKIP still fails (KC-13).

Coverage re-check: .gcda/.gcno are harvested generically from the staged copy (and the platform temp output dir) while build_host.sh runs, because several WPs delete out_host on exit. Only files newer than a per-WP marker are taken. gcc names objects <exe>-<module> when sources share one link; the module part decides test/stub exclusion, and gcov runs on the exact object name.


## 2. Tool versions (recorded with --version on the box, 2026-12-28, Debian 13 amd64)
| Tool | --version | Debian package |
|---|---|---|
| arm-none-eabi-gcc | 14.2.1 20241119 | gcc-arm-none-eabi 15:14.2.rel1-1 |
| gcc | 14.2.0 | gcc 4:14.2.0-1 (gcc-14 14.2.0-19) |
| cppcheck | 2.17.1 (misra.py at /usr/lib/x86_64-linux-gnu/cppcheck/addons/) | cppcheck 2.17.1-2 |
| clang-tidy | 19.1.7 | clang-tidy-19 1:19.1.7-3+b1 |
| gcovr | 7.2 | gcovr 7.2+really-1.1 |
| cmake | 3.31.6 | cmake 3.31.6-2 |
| ninja | 1.12.1 | ninja-build 1.12.1-1 |
| ripgrep | 14.1.1 | ripgrep 14.1.1-1+b4 |
| flock | util-linux 2.41.5 | util-linux 2.41.5-0+deb13u1 |
| Unity | 2.7.0 (vendored in each WP tests/unity) | not installed in image |

CMock is named in the brief and architecture section 18 but no WP uses it yet; not installed (Phase B decision).

## 3. Runner design (run_local.sh)
- WP set comes from the pinned list ci/wp_list.txt (sha256 pinned in run_local.sh). A listed WP whose directory is absent is reported as not present on this branch. A directory with scripts/build_host.sh that is not on the list fails discovery. Explicit WP names may be passed and must be on the list.
- Read-only on WP trees: WP scripts write and delete <wp>/out_host in their own tree, so each WP is copied with tar into ci/out/work/kdi1/<wp>/ (with ../tools/heavy.sh copied beside it so the relative lock path resolves; if ../tools/heavy.sh is absent, run_local.sh and scripts/superbuild.sh use the bundled ci/scripts/heavy.sh fallback, which scripts/kdi1_heavy_select.sh accepts only when its pinned sha256 matches and it is executable). The copy is retried up to 3 times if the source changes during the copy. sha256 of every file in the tested WP trees and in the Lead contract pack is taken before and after the run and compared.
- Gates per WP: scripts/build_host.sh exit status (its own tests, gcovr line/branch, clang-tidy, cppcheck+MISRA allowlist, M7 -O2 RELEASE); independent coverage re-check with gcov -b -g on out_host/revd_*/*.gcda (100% lines, branches, condition outcomes = MCDC; Unity, test_* objects, and objects compiled from tests/, stubs/ or fakes/ directories excluded; a variant directory with no .gcda fails, and a test/stub-only variant is a NOTE only if another variant of that WP reported production modules); FR-12 allowlist format; CMake+Ninja host build for REV_D=0/1 (for service and supervision: DEBUG host build with unit tests, plus a separate host RELEASE build of the production library with test hooks off) and, if the WP ships cmake/*.cmake, the Cortex-M7 build under ../tools/heavy.sh or, when that is absent, the verified bundled ci/scripts/heavy.sh.
- Contract gate (version-agnostic): runs the Lead's contracts/check.sh in place, read-only (TMPDIR=ci/out/tmp), then compares every file under each <wp>/contracts/ whose basename is a Lead contract file against the Lead's current copy by content (cmp, equivalent to sha256 equality). A contract-named file (osal.h, *_if.h, *_stub.c, contract_stubs.h) in <wp>/contracts/include or stubs that the Lead pack no longer has is stale and fails. Frozen WP1/WP2 header copies in other subfolders (frozen/, wp1/, wp2/, upstream/) are not compared.
- rg sweep (worker-rules pattern) over each tested WP and over ci/ (ci/out excluded); the pattern is assembled from fragments so the script does not match itself. Logs under ci/out are stripped of absolute path prefixes.
- Exit 0 only if no gate failed. Options: --contracts-only, --skip-contracts. FR-12 strict mode is unconditional for every WP; there is no --strict-fr12 option.

## 4. Workflow design
- Trigger: push/PR to main on firmware/**. Jobs: discover (lists firmware/*/scripts/build_host.sh), contracts (check.sh + copy sha256), wp (matrix, one job per WP, parallel, fail-fast false). Each job builds the image and runs run_local.sh inside it with the workspace mounted.
- Parallel jobs run on separate runners, so the shared flock only serialises within one runner; acceptable in CI.

## 5. Findings from the local runs
See the Phase A report. Open items are listed there.

## 6. UNVERIFIED
- Container image build and execution (daemon unavailable).
- Base image debian:trixie-slim digest; availability of the pinned Debian package versions in the archive at build time.
- Workflow execution on GitHub; action commit SHAs; repository layout mapping (firmware/ vs the box layout).
- actionlint not installed (not in apt, pip absent); YAML validated with yamllint only. hadolint not installed; Dockerfile checked by review and shellcheck not applicable.
