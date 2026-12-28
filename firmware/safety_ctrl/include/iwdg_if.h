#ifndef IWDG_IF_H
#define IWDG_IF_H

/* Abstract IWDG refresh (RM0468 §50.4.1: IWDG_KR = 0x0000 AAAA).
 * CONTRACT (ED-15): Strictly non-blocking (timeout = 0, no mutexes/busy-waits),
 * O(1) bounded WCET. WP1 owns IWDG init, IWDG_WINR (~25 ms), and privileged SVC gateway. */
void iwdg_if_refresh(void);

#endif /* IWDG_IF_H */
