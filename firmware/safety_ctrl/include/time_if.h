#ifndef TIME_IF_H
#define TIME_IF_H

#include <stdint.h>

/* Monotonic millisecond tick counter (wraps cleanly at 2^32 ms).
 * CONTRACT (ED-15): Strictly non-blocking, O(1) bounded WCET, unprivileged-safe. */
uint32_t time_if_ms(void);

#endif /* TIME_IF_H */
