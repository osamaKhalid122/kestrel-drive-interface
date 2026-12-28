/**
 * @file drv_uart.c
 * @brief WP6 USART3 transport: SPSC RX/TX rings (host ring model; target LL ISR is privileged).
 *
 * WP6-01: indices are C11 _Atomic, acquire on the consumer, release on the producer.
 * WP6-06: TX is a circular SPSC ring; RX overruns are counted.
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

#include "service_hooks_cfg.h"
#include "drv_uart.h"

#include <stdatomic.h>
#include <stddef.h>

static uint8_t           s_uart_rx_ring[DRV_UART_RING_BYTES];
static uint8_t           s_uart_tx_ring[DRV_UART_RING_BYTES];
static _Atomic uint32_t  s_uart_rx_head;
static _Atomic uint32_t  s_uart_rx_tail;
static _Atomic uint32_t  s_uart_tx_head;
static _Atomic uint32_t  s_uart_tx_tail;
static _Atomic uint32_t  s_uart_rx_overruns;
static bool              s_uart_init_done;

static uint32_t uart_next(uint32_t idx)
{
    return (idx + 1u) % DRV_UART_RING_BYTES;
}

drv_uart_status_t drv_uart_init(void)
{
    uint32_t i;

    const uint32_t ring_count = (uint32_t)(sizeof(s_uart_rx_ring) / sizeof(s_uart_rx_ring[0]));

    _Static_assert((sizeof(s_uart_rx_ring) / sizeof(s_uart_rx_ring[0])) == DRV_UART_RING_BYTES,
                   "UART RX ring has DRV_UART_RING_BYTES entries");
    _Static_assert((sizeof(s_uart_tx_ring) / sizeof(s_uart_tx_ring[0])) == DRV_UART_RING_BYTES,
                   "UART TX ring has DRV_UART_RING_BYTES entries");
    for (i = 0u; i < ring_count; i++) {
        s_uart_rx_ring[i] = 0u;
        s_uart_tx_ring[i] = 0u;
    }
    atomic_store_explicit(&s_uart_rx_head, 0u, memory_order_relaxed);
    atomic_store_explicit(&s_uart_rx_tail, 0u, memory_order_relaxed);
    atomic_store_explicit(&s_uart_tx_head, 0u, memory_order_relaxed);
    atomic_store_explicit(&s_uart_tx_tail, 0u, memory_order_relaxed);
    atomic_store_explicit(&s_uart_rx_overruns, 0u, memory_order_relaxed);
    s_uart_init_done = true;
    return DRV_UART_OK;
}

drv_uart_status_t drv_uart_read(uint8_t *buf, uint32_t max_len, uint32_t *out_len)
{
    drv_uart_status_t st = DRV_UART_OK;

    if ((out_len == NULL) || ((buf == NULL) && (max_len > 0u))) {
        st = DRV_UART_ERR_PARAM;
    } else if (!s_uart_init_done) {
        st = DRV_UART_ERR_NOT_INIT;
    } else {
        uint32_t n = 0u;
        uint32_t tail = atomic_load_explicit(&s_uart_rx_tail, memory_order_relaxed);
        uint32_t head = atomic_load_explicit(&s_uart_rx_head, memory_order_acquire);

        while ((n < max_len) && (tail != head)) {
            buf[n] = s_uart_rx_ring[tail];
            tail = uart_next(tail);
            n++;
        }
        atomic_store_explicit(&s_uart_rx_tail, tail, memory_order_release);
        *out_len = n;
    }
    return st;
}

drv_uart_status_t drv_uart_write(const uint8_t *buf, uint32_t len, uint32_t *out_len)
{
    drv_uart_status_t st = DRV_UART_OK;

    if ((out_len == NULL) || ((buf == NULL) && (len > 0u))) {
        st = DRV_UART_ERR_PARAM;
    } else if (!s_uart_init_done) {
        st = DRV_UART_ERR_NOT_INIT;
    } else {
        uint32_t n = 0u;
        uint32_t head = atomic_load_explicit(&s_uart_tx_head, memory_order_relaxed);
        uint32_t tail = atomic_load_explicit(&s_uart_tx_tail, memory_order_acquire);

        while (n < len) {
            uint32_t next = uart_next(head);
            if (next == tail) {
                break;
            }
            s_uart_tx_ring[head] = buf[n];
            head = next;
            n++;
        }
        atomic_store_explicit(&s_uart_tx_head, head, memory_order_release);
        *out_len = n;
    }
    return st;
}

/* RX producer (USART3 ISR on target; host test hook). */
/* Host model of the ISR side. Target USB/USART ISR wiring is phase B target work (UNVERIFIED). */
#if defined(KDI1_TEST_HOOKS)
static void uart_rx_push(const uint8_t *buf, uint32_t len)
{
    uint32_t i;
    uint32_t head = atomic_load_explicit(&s_uart_rx_head, memory_order_relaxed);
    uint32_t tail = atomic_load_explicit(&s_uart_rx_tail, memory_order_acquire);

    for (i = 0u; (i < len) && (buf != NULL); i++) {
        uint32_t next = uart_next(head);
        if (next != tail) {
            s_uart_rx_ring[head] = buf[i];
            head = next;
        } else {
            uint32_t ov = atomic_load_explicit(&s_uart_rx_overruns, memory_order_relaxed);
            if (ov < 0xFFFFFFFFu) {
                ov++;
            }
            atomic_store_explicit(&s_uart_rx_overruns, ov, memory_order_release);
        }
    }
    atomic_store_explicit(&s_uart_rx_head, head, memory_order_release);
}

static uint32_t uart_tx_pop(uint8_t *buf, uint32_t max_len)
{
    uint32_t n = 0u;
    uint32_t tail = atomic_load_explicit(&s_uart_tx_tail, memory_order_relaxed);
    uint32_t head = atomic_load_explicit(&s_uart_tx_head, memory_order_acquire);

    while ((n < max_len) && (tail != head) && (buf != NULL)) {
        buf[n] = s_uart_tx_ring[tail];
        tail = uart_next(tail);
        n++;
    }
    atomic_store_explicit(&s_uart_tx_tail, tail, memory_order_release);
    return n;
}

#endif /* KDI1_TEST_HOOKS */
#if defined(KDI1_TEST_HOOKS)
void drv_uart_test_inject_rx(const uint8_t *buf, uint32_t len);
void drv_uart_test_inject_rx(const uint8_t *buf, uint32_t len)
{
    uart_rx_push(buf, len);
}

uint32_t drv_uart_test_take_tx(uint8_t *buf, uint32_t max_len);
uint32_t drv_uart_test_take_tx(uint8_t *buf, uint32_t max_len)
{
    return uart_tx_pop(buf, max_len);
}
#endif /* KDI1_TEST_HOOKS */

uint32_t drv_uart_rx_overrun_count(void)
{
    return atomic_load_explicit(&s_uart_rx_overruns, memory_order_acquire);
}

#if defined(KDI1_TEST_HOOKS)
void drv_uart_test_set_rx_overruns(uint32_t v);
void drv_uart_test_set_rx_overruns(uint32_t v)
{
    atomic_store_explicit(&s_uart_rx_overruns, v, memory_order_relaxed);
}
#endif /* KDI1_TEST_HOOKS */
