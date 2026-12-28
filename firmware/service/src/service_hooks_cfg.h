#ifndef KDI1_SERVICE_HOOKS_CFG_H
#define KDI1_SERVICE_HOOKS_CFG_H

/**
 * @file service_hooks_cfg.h
 * @brief Test-hook gating for WP6.
 *
 * All WP6 host-test hooks compile only under KDI1_TEST_HOOKS. The shared
 * sanitizer stage and older host builds define SERVICE_TEST_HOOKS /
 * SERVICE_HOST_BOUNDED_LOOP instead, so those names are mapped onto
 * KDI1_TEST_HOOKS here. Defining any of them in a RELEASE build is an error.
 */

#if (defined(SERVICE_TEST_HOOKS) || defined(SERVICE_HOST_BOUNDED_LOOP)) && !defined(KDI1_TEST_HOOKS)
#define KDI1_TEST_HOOKS 1
#endif

#if defined(KDI1_TEST_HOOKS) && defined(BUILD_PROFILE_RELEASE)
#error "KDI1_TEST_HOOKS (or SERVICE_TEST_HOOKS / SERVICE_HOST_BOUNDED_LOOP) must not be defined in a RELEASE build"
#endif

#endif /* KDI1_SERVICE_HOOKS_CFG_H */
