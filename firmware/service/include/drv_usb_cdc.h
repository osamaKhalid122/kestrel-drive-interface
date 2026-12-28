#ifndef KDI1_DRV_USB_CDC_H
#define KDI1_DRV_USB_CDC_H

/**
 * @file drv_usb_cdc.h
 * @brief WP6 USB CDC ACM transport (OTG_HS embedded FS PHY, PA11/PA12).
 *
 * Citations:
 *   - Architecture v1.5 section 15: USB CDC ACM device on OTG_HS embedded FS PHY.
 *   - Architecture v1.5 section 22.1 "USB VBUS" and pinmap.md section 3.7:
 *     VBUS is not sensed; VBUS sensing disabled (RM0468 Rev 3 p.2646) and
 *     B-session valid forced via BVALOEN/BVALO in OTG_GOTGCTL (RM0468 Rev 3 p.2666).
 *   - Architecture v1.5 section 7: USB CDC buffers in SRAM4 (0x3800 0000),
 *     Normal non-cacheable shareable. WP1 linker section ".usb_cdc_buf".
 *   - Architecture v1.5 section 6: HAL PCD + ST USB Device library (CDC).
 *
 * Phase A: API only; host build provides an in-memory ring stub. The target
 * driver is Phase B.
 */

#include "service_hooks_cfg.h"
#include <stdbool.h>
#include <stdint.h>

/** @brief Static RX/TX ring capacity per direction (bytes). UNVERIFIED sizing choice. */
#define DRV_USB_CDC_RING_BYTES          (512u)

/**
 * @brief Size of the service-task MPU region over .usb_cdc_buf (bytes).
 *
 * Power of two and >= the rings (Lead ruling 5). ARM MPU regions are at least
 * 32 bytes and a power of two, aligned to their size (PM0253 section 4.5).
 */
#define DRV_USB_CDC_MPU_REGION_BYTES    (2048u)

/** @brief Section attribute placing buffers in SRAM4 via WP1 linker ".usb_cdc_buf". */
#if defined(SERVICE_TARGET_STM32H7)
#define DRV_USB_CDC_SRAM4 __attribute__((section(".usb_cdc_buf")))
#else
#define DRV_USB_CDC_SRAM4
#endif
#define DRV_USB_CDC_ALIGNED __attribute__((aligned(DRV_USB_CDC_MPU_REGION_BYTES)))

typedef enum {
    DRV_USB_CDC_OK = 0u,
    DRV_USB_CDC_ERR_PARAM = 1u,
    DRV_USB_CDC_ERR_NOT_INIT = 2u
} drv_usb_cdc_status_t;

/**
 * @brief Initialise the USB CDC device (VBUS sensing off, B-session forced valid).
 * @context Pre-scheduler init (privileged). Never from ISR.
 */
drv_usb_cdc_status_t drv_usb_cdc_init(void);

/**
 * @brief Copy up to max_len received bytes out of the RX ring (non-blocking).
 * @param buf      Destination (non-null when max_len > 0).
 * @param max_len  Maximum bytes to copy.
 * @param out_len  Receives number of bytes copied (0 when ring empty).
 * @context service task only. Never from ISR.
 */
drv_usb_cdc_status_t drv_usb_cdc_read(uint8_t *buf, uint32_t max_len, uint32_t *out_len);

/**
 * @brief Queue up to len bytes for transmission (non-blocking, may accept fewer).
 * @param buf       Source (non-null when len > 0).
 * @param len       Bytes offered.
 * @param out_len   Receives number of bytes accepted.
 * @context service task only. Never from ISR.
 */
drv_usb_cdc_status_t drv_usb_cdc_write(const uint8_t *buf, uint32_t len, uint32_t *out_len);

/**
 * @brief True when the USB host has configured the CDC device (session active).
 * @context service task only.
 */
bool drv_usb_cdc_is_connected(void);

/** @brief Saturating count of USB RX bytes dropped because the RX ring was full. */
uint32_t drv_usb_cdc_rx_overrun_count(void);

#if defined(KDI1_TEST_HOOKS)
/* Host-test only RX injection. */
void drv_usb_cdc_test_inject_rx(const uint8_t *buf, uint32_t len);
void drv_usb_cdc_test_set_connected(bool connected);
uint32_t drv_usb_cdc_test_take_tx(uint8_t *buf, uint32_t max_len);
void drv_usb_cdc_test_set_rx_overruns(uint32_t v);
#endif

/**
 * @brief Base address of the .usb_cdc_buf object (for the service-task MPU region).
 * @context Privileged init (task creation) or host test.
 */
const uint8_t *drv_usb_cdc_buf_base(void);

/* Lead macro standard: test hooks must never be compiled into a RELEASE build. */
#if defined(KDI1_TEST_HOOKS) && defined(BUILD_PROFILE_RELEASE)
#error "KDI1_TEST_HOOKS must not be defined in a BUILD_PROFILE_RELEASE build"
#endif
#if defined(SERVICE_TEST_HOOKS) && defined(BUILD_PROFILE_RELEASE)
#error "SERVICE_TEST_HOOKS must not be defined in a BUILD_PROFILE_RELEASE build"
#endif
#if defined(SERVICE_HOST_BOUNDED_LOOP) && defined(BUILD_PROFILE_RELEASE)
#error "SERVICE_HOST_BOUNDED_LOOP must not be defined in a BUILD_PROFILE_RELEASE build"
#endif

#endif /* KDI1_DRV_USB_CDC_H */
