/**
 * @file drv_usb_cdc.c
 * @brief WP6 USB CDC transport: SPSC RX/TX rings in .usb_cdc_buf (SRAM4).
 *
 * WP6-01: ring indices are C11 _Atomic; the producer publishes with release,
 * the consumer observes with acquire. WP6-06: TX is a circular SPSC ring and
 * RX overruns are counted. AC-W6-01: buffers and indices share one 2 KB,
 * 2 KB-aligned object in .usb_cdc_buf (see design note for the 1 KB conflict).
 * The USB ISR side is privileged; the service task is the RX consumer and TX producer.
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
#include "drv_usb_cdc.h"

#include <stdatomic.h>
#include <stddef.h>

typedef struct {
    uint8_t          rx[DRV_USB_CDC_RING_BYTES];
    uint8_t          tx[DRV_USB_CDC_RING_BYTES];
    _Atomic uint32_t rx_head;     /**< Producer: USB ISR. */
    _Atomic uint32_t rx_tail;     /**< Consumer: service task. */
    _Atomic uint32_t tx_head;     /**< Producer: service task. */
    _Atomic uint32_t tx_tail;     /**< Consumer: USB ISR. */
    _Atomic uint32_t rx_overruns; /**< Producer: USB ISR. */
    _Atomic bool     connected;   /**< Producer: USB ISR. */
    uint8_t          pad[DRV_USB_CDC_MPU_REGION_BYTES - (2u * DRV_USB_CDC_RING_BYTES) - 24u];
} drv_usb_cdc_bufs_t;

static drv_usb_cdc_bufs_t DRV_USB_CDC_SRAM4 DRV_USB_CDC_ALIGNED s_usb_bufs;
static bool s_usb_init_done;

_Static_assert(sizeof(drv_usb_cdc_bufs_t) == DRV_USB_CDC_MPU_REGION_BYTES,
               "usb buffer object must fill the power-of-two MPU region exactly");
_Static_assert((DRV_USB_CDC_MPU_REGION_BYTES & (DRV_USB_CDC_MPU_REGION_BYTES - 1u)) == 0u,
               "MPU region size must be a power of two");

#define s_usb_rx_ring (s_usb_bufs.rx)
#define s_usb_tx_ring (s_usb_bufs.tx)

static uint32_t usb_next(uint32_t idx)
{
    return (idx + 1u) % DRV_USB_CDC_RING_BYTES;
}

drv_usb_cdc_status_t drv_usb_cdc_init(void)
{
    uint32_t i;

    const uint32_t ring_count = (uint32_t)(sizeof(s_usb_bufs.rx) / sizeof(s_usb_bufs.rx[0]));

    _Static_assert((sizeof(s_usb_bufs.rx) / sizeof(s_usb_bufs.rx[0])) == DRV_USB_CDC_RING_BYTES,
                   "USB RX ring has DRV_USB_CDC_RING_BYTES entries");
    _Static_assert((sizeof(s_usb_bufs.tx) / sizeof(s_usb_bufs.tx[0])) == DRV_USB_CDC_RING_BYTES,
                   "USB TX ring has DRV_USB_CDC_RING_BYTES entries");
    for (i = 0u; i < ring_count; i++) {
        s_usb_rx_ring[i] = 0u;
        s_usb_tx_ring[i] = 0u;
    }
    for (i = 0u; i < (uint32_t)sizeof(s_usb_bufs.pad); i++) {
        s_usb_bufs.pad[i] = 0u;
    }
    atomic_store_explicit(&s_usb_bufs.rx_head, 0u, memory_order_relaxed);
    atomic_store_explicit(&s_usb_bufs.rx_tail, 0u, memory_order_relaxed);
    atomic_store_explicit(&s_usb_bufs.tx_head, 0u, memory_order_relaxed);
    atomic_store_explicit(&s_usb_bufs.tx_tail, 0u, memory_order_relaxed);
    atomic_store_explicit(&s_usb_bufs.rx_overruns, 0u, memory_order_relaxed);
    atomic_store_explicit(&s_usb_bufs.connected, false, memory_order_relaxed);
    s_usb_init_done = true;
    return DRV_USB_CDC_OK;
}

/* RX consumer (service task). */
drv_usb_cdc_status_t drv_usb_cdc_read(uint8_t *buf, uint32_t max_len, uint32_t *out_len)
{
    drv_usb_cdc_status_t st = DRV_USB_CDC_OK;

    if ((out_len == NULL) || ((buf == NULL) && (max_len > 0u))) {
        st = DRV_USB_CDC_ERR_PARAM;
    } else if (!s_usb_init_done) {
        st = DRV_USB_CDC_ERR_NOT_INIT;
    } else {
        uint32_t n = 0u;
        uint32_t tail = atomic_load_explicit(&s_usb_bufs.rx_tail, memory_order_relaxed);
        uint32_t head = atomic_load_explicit(&s_usb_bufs.rx_head, memory_order_acquire);

        while ((n < max_len) && (tail != head)) {
            buf[n] = s_usb_rx_ring[tail];
            tail = usb_next(tail);
            n++;
        }
        atomic_store_explicit(&s_usb_bufs.rx_tail, tail, memory_order_release);
        *out_len = n;
    }
    return st;
}

/* TX producer (service task). */
drv_usb_cdc_status_t drv_usb_cdc_write(const uint8_t *buf, uint32_t len, uint32_t *out_len)
{
    drv_usb_cdc_status_t st = DRV_USB_CDC_OK;

    if ((out_len == NULL) || ((buf == NULL) && (len > 0u))) {
        st = DRV_USB_CDC_ERR_PARAM;
    } else if (!s_usb_init_done) {
        st = DRV_USB_CDC_ERR_NOT_INIT;
    } else {
        uint32_t n = 0u;
        uint32_t head = atomic_load_explicit(&s_usb_bufs.tx_head, memory_order_relaxed);
        uint32_t tail = atomic_load_explicit(&s_usb_bufs.tx_tail, memory_order_acquire);

        while (n < len) {
            uint32_t next = usb_next(head);
            if (next == tail) {
                break; /* full: one slot kept empty */
            }
            s_usb_tx_ring[head] = buf[n];
            head = next;
            n++;
        }
        atomic_store_explicit(&s_usb_bufs.tx_head, head, memory_order_release);
        *out_len = n;
    }
    return st;
}

/* RX producer (privileged USB ISR on target; host test hook). */
/* Host model of the ISR side. Target USB/USART ISR wiring is phase B target work (UNVERIFIED). */
#if defined(KDI1_TEST_HOOKS)
static void usb_rx_push(const uint8_t *buf, uint32_t len)
{
    uint32_t i;
    uint32_t head = atomic_load_explicit(&s_usb_bufs.rx_head, memory_order_relaxed);
    uint32_t tail = atomic_load_explicit(&s_usb_bufs.rx_tail, memory_order_acquire);

    for (i = 0u; (i < len) && (buf != NULL); i++) {
        uint32_t next = usb_next(head);
        if (next != tail) {
            s_usb_rx_ring[head] = buf[i];
            head = next;
        } else {
            uint32_t ov = atomic_load_explicit(&s_usb_bufs.rx_overruns, memory_order_relaxed);
            if (ov < 0xFFFFFFFFu) {
                ov++;
            }
            atomic_store_explicit(&s_usb_bufs.rx_overruns, ov, memory_order_release);
        }
    }
    atomic_store_explicit(&s_usb_bufs.rx_head, head, memory_order_release);
}

/* TX consumer (privileged USB ISR on target; host test hook drains it). */
static uint32_t usb_tx_pop(uint8_t *buf, uint32_t max_len)
{
    uint32_t n = 0u;
    uint32_t tail = atomic_load_explicit(&s_usb_bufs.tx_tail, memory_order_relaxed);
    uint32_t head = atomic_load_explicit(&s_usb_bufs.tx_head, memory_order_acquire);

    while ((n < max_len) && (tail != head) && (buf != NULL)) {
        buf[n] = s_usb_tx_ring[tail];
        tail = usb_next(tail);
        n++;
    }
    atomic_store_explicit(&s_usb_bufs.tx_tail, tail, memory_order_release);
    return n;
}

#endif /* KDI1_TEST_HOOKS */
#if defined(KDI1_TEST_HOOKS)
void drv_usb_cdc_test_inject_rx(const uint8_t *buf, uint32_t len);
void drv_usb_cdc_test_inject_rx(const uint8_t *buf, uint32_t len)
{
    usb_rx_push(buf, len);
}

void drv_usb_cdc_test_set_connected(bool connected);
void drv_usb_cdc_test_set_connected(bool connected)
{
    atomic_store_explicit(&s_usb_bufs.connected, connected, memory_order_release);
}

uint32_t drv_usb_cdc_test_take_tx(uint8_t *buf, uint32_t max_len);
uint32_t drv_usb_cdc_test_take_tx(uint8_t *buf, uint32_t max_len)
{
    return usb_tx_pop(buf, max_len);
}
#endif /* KDI1_TEST_HOOKS */

bool drv_usb_cdc_is_connected(void)
{
    return s_usb_init_done && atomic_load_explicit(&s_usb_bufs.connected, memory_order_acquire);
}

uint32_t drv_usb_cdc_rx_overrun_count(void)
{
    return atomic_load_explicit(&s_usb_bufs.rx_overruns, memory_order_acquire);
}

const uint8_t *drv_usb_cdc_buf_base(void)
{
    return &s_usb_bufs.rx[0];
}

#if defined(KDI1_TEST_HOOKS)
void drv_usb_cdc_test_set_rx_overruns(uint32_t v);
void drv_usb_cdc_test_set_rx_overruns(uint32_t v)
{
    atomic_store_explicit(&s_usb_bufs.rx_overruns, v, memory_order_relaxed);
}
#endif /* KDI1_TEST_HOOKS */
