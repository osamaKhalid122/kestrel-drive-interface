#ifndef KDI1_SAFETY_CTRL_STUB_H
#define KDI1_SAFETY_CTRL_STUB_H

/* WP6 host-test double controls for WP2 safety_ctrl. Host tests only. */

/* Lead macro standard: host-test code must never be compiled into a RELEASE build. */
#if defined(KDI1_TEST_HOOKS) && defined(BUILD_PROFILE_RELEASE)
#error "KDI1_TEST_HOOKS must not be defined in a BUILD_PROFILE_RELEASE build"
#endif
#if defined(SERVICE_TEST_HOOKS) && defined(BUILD_PROFILE_RELEASE)
#error "SERVICE_TEST_HOOKS must not be defined in a BUILD_PROFILE_RELEASE build"
#endif
#if defined(SERVICE_HOST_BOUNDED_LOOP) && defined(BUILD_PROFILE_RELEASE)
#error "SERVICE_HOST_BOUNDED_LOOP must not be defined in a BUILD_PROFILE_RELEASE build"
#endif
#if defined(BUILD_PROFILE_RELEASE)
#error "WP6 host-test / host-stub translation unit must not be compiled in a BUILD_PROFILE_RELEASE build"
#endif

#include <stdbool.h>
#include <stdint.h>

#include "safety_ctrl.h"

void safety_stub_reset(void);
void safety_stub_set_state(safety_state_t state);
void safety_stub_set_results(bool enable_ok, bool disable_ok, bool clear_ok);
bool safety_stub_unlocked(void);
uint32_t safety_stub_enable_count(void);
uint32_t safety_stub_disable_count(void);
uint32_t safety_stub_clear_count(void);

#endif /* KDI1_SAFETY_CTRL_STUB_H */
