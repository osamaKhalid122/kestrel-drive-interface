#ifndef KDI1_BSP_CONFIG_H
#define KDI1_BSP_CONFIG_H

/*
 * KDI-1 WP1 Platform Build Configuration & Safety Guards
 * Architecture: v1.2 (ASIL D architecture, not achieved; rev D is QM per D1)
 *
 * Profile guard (WP2-ED-24 / AC-04):
 *   Exactly one of BUILD_PROFILE_DEBUG or BUILD_PROFILE_RELEASE must be defined.
 */
#if defined(BUILD_PROFILE_DEBUG) && defined(BUILD_PROFILE_RELEASE)
#error "Define only one of BUILD_PROFILE_DEBUG or BUILD_PROFILE_RELEASE"
#endif

#if !defined(BUILD_PROFILE_DEBUG) && !defined(BUILD_PROFILE_RELEASE)
#error "Must define either BUILD_PROFILE_DEBUG or BUILD_PROFILE_RELEASE"
#endif

/* Board revision D flag: 0 = rev C, 1 = rev D (adds PD5 OV_FAULT_MCU, PA6 LV_OUT_SENSE) */
#ifndef KDI1_BOARD_REV_D
#define KDI1_BOARD_REV_D (0)
#endif

/* Board revision E flag (architecture v1.2 D1): gates Phase 2 ext_wdg_if (0 for rev C/D) */
#ifndef KDI1_BOARD_REV_E
#define KDI1_BOARD_REV_E (0)
#endif

#if (KDI1_BOARD_REV_D != 0) && (KDI1_BOARD_REV_D != 1)
#error "KDI1_BOARD_REV_D must be 0 or 1"
#endif

#if (KDI1_BOARD_REV_E != 0) && (KDI1_BOARD_REV_E != 1)
#error "KDI1_BOARD_REV_E must be 0 or 1"
#endif

/* FreeRTOS static-allocation policy (architecture v1.2 Section 3 & Section 20) */
#define KDI1_SUPPORT_DYNAMIC_ALLOCATION (0u)

/* Section placement macro for privileged code on target (no-op on host) */
#if defined(PLATFORM_TARGET_STM32H7)
#define KDI1_PRIV_FUNC __attribute__((section(".privileged_functions")))
#else
#define KDI1_PRIV_FUNC
#endif

#endif /* KDI1_BSP_CONFIG_H */
