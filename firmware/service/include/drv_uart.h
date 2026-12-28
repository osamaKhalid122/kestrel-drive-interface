#ifndef KDI1_DRV_UART_H
#define KDI1_DRV_UART_H

/**
 * @file drv_uart.h
 * @brief WP6 USART3 console transport (PD8 TX / PD9 RX, AF7), interrupt-driven rings.
 *
 * Citations:
 *   - pinmap.md section 1 rows 55/56: PD8 UART3_TX, PD9 UART3_RX, AF7
 *     (DS13313 Rev 5 Table 7 p.64).
 *   - Architecture v1.5 section 6: USART3 uses LL, small interrupt-driven ring buffers.
 *   - Architecture v1.5 section 4: USART3 IRQ priority 8.
 *   - Architecture v1.5 section 15: same ASCII command set on UART3.
 *
 * Phase A: API only; host build provides an in-memory ring stub. The target
 * driver is Phase B. Line format (baud, parity, stop bits) is not specified by
 * any KDI-1 document: UNVERIFIED.
 */

#include "service_hooks_cfg.h"
#include <stdbool.h>
#include <stdint.h>

/** @brief Static RX/TX ring capacity per direction (bytes). UNVERIFIED sizing choice. */
#define DRV_UART_RING_BYTES             (256u)

typedef enum {
    DRV_UART_OK = 0u,
    DRV_UART_ERR_PARAM = 1u,
    DRV_UART_ERR_NOT_INIT = 2u
} drv_uart_status_t;

/** @brief Initialise USART3 and its rings. @context Pre-scheduler init (privileged). */
drv_uart_status_t drv_uart_init(void);

/**
 * @brief Copy up to max_len received bytes out of the RX ring (non-blocking).
 * @context service task only. Never from ISR.
 */
drv_uart_status_t drv_uart_read(uint8_t *buf, uint32_t max_len, uint32_t *out_len);

/**
 * @brief Queue up to len bytes for transmission (non-blocking, may accept fewer).
 * @context service task only. Never from ISR.
 */
drv_uart_status_t drv_uart_write(const uint8_t *buf, uint32_t len, uint32_t *out_len);

/** @brief Count of RX bytes dropped because the RX ring was full (diagnostics). */
uint32_t drv_uart_rx_overrun_count(void);

#if defined(KDI1_TEST_HOOKS)
/* Host-test only RX injection. */
void drv_uart_test_inject_rx(const uint8_t *buf, uint32_t len);
uint32_t drv_uart_test_take_tx(uint8_t *buf, uint32_t max_len);
void drv_uart_test_set_rx_overruns(uint32_t v);
#endif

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

#endif /* KDI1_DRV_UART_H */
