#ifndef LV_OUTPUT_IF_H
#define LV_OUTPUT_IF_H

#include <stdbool.h>

/* PD3 (LV_EN, pin 84, active high, R49 100 kOhm pull-down to GND).
 * CONTRACT (ED-15): Strictly non-blocking (timeout = 0, no mutexes/busy-waits),
 * O(1) bounded WCET. On target, WP1 owns the privileged SVC gateway (TSR-02, AC-03)
 * and one coordinated GPIOD_LCKR lock at end of BSP init (ED-21).
 * Precondition (ED-11): lv_output_init_safe() runs before scheduler start with IRQs masked. */
void lv_output_init_safe(void);
void lv_output_set(bool on);
bool lv_output_verify_config(bool expected_on);      /* UM2331 GPIO_SM_0 runtime (SVC #0xCA on target) */
bool lv_output_verify_config_boot(bool expected_on); /* Privileged pre-scheduler boot-only GPIO_SM_0 */

#endif /* LV_OUTPUT_IF_H */
