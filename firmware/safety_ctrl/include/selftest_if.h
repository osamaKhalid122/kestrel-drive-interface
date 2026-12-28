#ifndef SELFTEST_IF_H
#define SELFTEST_IF_H

#include <stdbool.h>

/* Startup & runtime self-test interface (TSR-14, ED-09).
 * CONTRACT (ED-15): Strictly non-blocking (timeout = 0, no mutexes/busy-waits),
 * O(1) bounded WCET, safe from unprivileged task context.
 * Precondition (ED-09): Synchronous startup self-tests complete BEFORE
 * safety_ctrl_init() / vTaskStartScheduler(), so selftest_if_passed() returns
 * final startup pass/fail. Runtime self-tests use 3-state selftest_result_t. */
typedef enum {
    SELFTEST_PENDING = 0u,
    SELFTEST_PASS = 1u,
    SELFTEST_FAIL = 2u
} selftest_result_t;

bool              selftest_if_passed(void);
selftest_result_t selftest_if_runtime_status(void);

#endif /* SELFTEST_IF_H */
