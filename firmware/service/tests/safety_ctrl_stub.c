/**
 * @file safety_ctrl_stub.c
 * @brief WP6 host-test double for the WP2 safety_ctrl API (frozen safety_ctrl.h).
 *
 * Host tests only. Never linked into target firmware.
 */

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

#include "safety_ctrl.h"
#include "safety_ctrl_stub.h"

#include <stddef.h>

static safety_state_t s_state;
static bool           s_unlocked;
static bool           s_enable_ok;
static bool           s_disable_ok;
static bool           s_clear_ok;
static uint32_t       s_enable_count;
static uint32_t       s_disable_count;
static uint32_t       s_clear_count;

void safety_stub_reset(void)
{
    s_state = SAFETY_STATE_SAFE_OFF;
    s_unlocked = false;
    s_enable_ok = true;
    s_disable_ok = true;
    s_clear_ok = true;
    s_enable_count = 0u;
    s_disable_count = 0u;
    s_clear_count = 0u;
}

void safety_stub_set_state(safety_state_t state)
{
    s_state = state;
}

void safety_stub_set_results(bool enable_ok, bool disable_ok, bool clear_ok)
{
    s_enable_ok = enable_ok;
    s_disable_ok = disable_ok;
    s_clear_ok = clear_ok;
}

bool safety_stub_unlocked(void)
{
    return s_unlocked;
}

uint32_t safety_stub_enable_count(void)
{
    return s_enable_count;
}

uint32_t safety_stub_disable_count(void)
{
    return s_disable_count;
}

uint32_t safety_stub_clear_count(void)
{
    return s_clear_count;
}

bool safety_ctrl_request(safety_request_t req, safety_source_t src)
{
    bool ok = false;

    (void)src;
    if (req == SAFETY_REQ_ENABLE) {
        s_enable_count++;
        ok = s_enable_ok;
        if (ok) {
            s_state = SAFETY_STATE_LV_ON;
        }
    } else if (req == SAFETY_REQ_DISABLE) {
        s_disable_count++;
        ok = s_disable_ok;
        if (ok) {
            s_state = SAFETY_STATE_SAFE_OFF;
        }
    } else {
        ok = false;
    }
    return ok;
}

bool safety_ctrl_clear_fault(safety_source_t src)
{
    (void)src;
    s_clear_count++;
    return s_clear_ok;
}

bool safety_ctrl_set_unlock(bool unlocked, safety_source_t src)
{
    (void)src;
    s_unlocked = unlocked;
    return true;
}

safety_state_t safety_ctrl_get_state(void)
{
    return s_state;
}
