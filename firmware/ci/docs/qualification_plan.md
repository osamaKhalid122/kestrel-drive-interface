# KDI-1 WP8 - ISO 26262-8 Clause 12 qualification evidence template (D2)

Status: skeleton, Rev 1. Free process artifact only; no paid tools.
Claim context: "ASIL D architecture, not achieved" (architecture D1).

## 1. Tool classification (ISO 26262-8 clause 11)
| Tool | Version (box, --version) | Use | TI (impact) | TD (detection) | TCL | Notes |
|---|---|---|---|---|---|---|
| arm-none-eabi-gcc | 14.2.1 | target compiler/linker | TI2 | TD1? | to be assessed | UNVERIFIED TD: relies on tests + Review |
| gcc | 14.2.0 | host test compiler | TI2 | TD1? | to be assessed | host only |
| cppcheck + misra.py | 2.17.1 | MISRA/static analysis | TI1 | - | TCL1 | analysis only, no code output |
| clang-tidy | 19.1.7 | CERT/bugprone checks | TI1 | - | TCL1 | analysis only |
| gcov/gcovr | 7.2 | coverage | TI1 | - | TCL1 | reporting only |
| cmake / ninja | 3.31.6 / 1.12.1 | build orchestration | TI2 | TD1? | to be assessed | build errors usually detected |
| Unity | 2.7.0 | host test framework | TI1 | - | TCL1 | test only |

TI/TD/TCL values above are proposals for the Lead and Osama to confirm; UNVERIFIED.

## 2. FreeRTOS-MPU (static allocation) software component qualification checklist
- [ ] Component identification: FreeRTOS kernel version and MPU port, source provenance and hash recorded.
- [ ] Requirements allocated to the kernel listed (task scheduling, queues, mutexes, static allocation only).
- [ ] Configuration audited: configSUPPORT_DYNAMIC_ALLOCATION = 0, configSUPPORT_STATIC_ALLOCATION = 1.
- [ ] osal_* wrapper coverage: every kernel call used by KDI-1 goes through osal (D2).
- [ ] Requirements-based host tests for the osal wrapper (WP1) with 100% line/branch and MCDC where applicable.
- [ ] Target integration tests listed (run by Osama; no hardware is touched by CI).
- [ ] Known anomalies / errata reviewed and impact assessed.
- [ ] Safety manual constraints (if any) traced.
- [ ] Qualification verdict and approver (Lead, then Osama).

## 3. CI evidence to archive per merge to main
- run_local.sh summary (out/summary.txt) and logs.
- Pinned contracts manifest (ci/contracts.manifest.sha256) and contracts.manifest.version.
- Tool versions printed by the runner.
- Stack-usage (.su) and linker .map reports from the superbuild.

`scripts/superbuild.sh` is not invoked by `run_local.sh` or by `.github/workflows/firmware-ci.yml`. It is a manual evidence step and runs at integration/bring-up. The WP8 self-test only configures the superbuild CMake project.
