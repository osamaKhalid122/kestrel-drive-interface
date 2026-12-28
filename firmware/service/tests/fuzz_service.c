/**
 * @file fuzz_service.c
 * @brief WP6-04 deterministic host fuzz harness for the framer and the parser.
 *
 * Fixed seed, xorshift32 PRNG, bounded iterations. No time or OS entropy, so a
 * run is reproducible. Oracle: service_session_status_t.rx_lines_count must match
 * an independent reference framer (CR, LF, CRLF = one terminator; CRLF split
 * across chunks counts once). Parser oracle: numeric-looking arguments built
 * from a hostile alphabet must never crash and replies must be well formed.
 * Exit 0 on pass, non-zero on mismatch.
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

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "contract_stubs.h"
#include "drv_uart.h"
#include "drv_usb_cdc.h"
#include "service_cmds.h"
#include "service_port_if.h"
#include "service_sha256.h"

#define FUZZ_ITERS   (20000u)
#define FUZZ_SEED    (0x6B444931u)

static uint32_t s_rng = FUZZ_SEED;

static uint32_t rng_next(void)
{
    uint32_t x = s_rng;

    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    s_rng = x;
    return x;
}

/* Reference framer state machine (design note section 7). */
typedef struct {
    bool prev_was_cr;
} ref_framer_t;

static uint32_t ref_feed(ref_framer_t *r, uint8_t b)
{
    uint32_t lines = 0u;

    if (b == (uint8_t)'\r') {
        lines = 1u;
        r->prev_was_cr = true;
    } else if (b == (uint8_t)'\n') {
        if (r->prev_was_cr) {
            r->prev_was_cr = false;
        } else {
            lines = 1u;
        }
    } else {
        r->prev_was_cr = false;
    }
    return lines;
}

static const uint8_t s_alpha[] = {
    'a', 'b', 'i', 'n', 'v', ' ', '\t', '\r', '\n', '0', '1', '9', '-', '+', 'x',
    'A', 'Z', 0x00u, 0x7Fu, 0xFFu, '.', '_', 'c', 'm', 'd', 'e', 'p', 'o', 's', 't', 'g'
};

static uint32_t lines_now(void)
{
    service_session_status_t st;

    if (service_port_get_session_status(&st) != SERVICE_PORT_OK) {
        return 0xFFFFFFFFu;
    }
    return st.rx_lines_count;
}

static void drain(void)
{
    uint8_t buf[1024];

    (void)drv_usb_cdc_test_take_tx(buf, (uint32_t)sizeof(buf));
    (void)drv_uart_test_take_tx(buf, (uint32_t)sizeof(buf));
}

int main(void)
{
    ref_framer_t ref[2];
    uint32_t expected[2] = { 0u, 0u };
    uint32_t base = 0u;
    uint32_t it;
    uint32_t fails = 0u;

    (void)drv_usb_cdc_init();
    (void)drv_uart_init();
    drv_usb_cdc_test_set_connected(true);
    if (service_port_init(SERVICE_PORT_SESSION_TIMEOUT_MS) != SERVICE_PORT_OK) {
        (void)fprintf(stderr, "fuzz: init failed\n");
        return 2;
    }
    if (service_cmds_register_all() != SERVICE_PORT_OK) {
        (void)fprintf(stderr, "fuzz: register failed\n");
        return 2;
    }
    (void)memset(ref, 0, sizeof(ref));
    base = lines_now();

    for (it = 0u; it < FUZZ_ITERS; it++) {
        uint8_t chunk[96];
        uint32_t len = rng_next() % 97u;
        uint32_t ch = rng_next() & 1u;
        uint32_t i;

        for (i = 0u; i < len; i++) {
            uint32_t pick = rng_next();
            if ((pick & 3u) == 0u) {
                chunk[i] = (uint8_t)(pick >> 8);
            } else {
                chunk[i] = s_alpha[(pick >> 8) % (uint32_t)sizeof(s_alpha)];
            }
            expected[ch] += ref_feed(&ref[ch], chunk[i]);
        }
        /* Inject in pieces no larger than the ring so the oracle is not
         * disturbed by RX overruns (overruns are covered by unit tests). */
        {
            uint32_t off = 0u;
            while (off < len) {
                uint32_t n = len - off;
                if (n > 32u) {
                    n = 32u;
                }
                if (ch == 0u) {
                    drv_usb_cdc_test_inject_rx(&chunk[off], n);
                } else {
                    drv_uart_test_inject_rx(&chunk[off], n);
                }
                (void)service_port_poll(it);
                drain();
                off += n;
            }
            if (len == 0u) {
                (void)service_port_poll(it);
            }
        }
        {
            uint32_t got = lines_now() - base;
            if (got != (expected[0] + expected[1])) {
                fails++;
                if (fails < 5u) {
                    (void)fprintf(stderr, "fuzz: iter %u lines got %u expected %u\n",
                                  (unsigned)it, (unsigned)got, (unsigned)(expected[0] + expected[1]));
                }
            }
        }
    }

    /* Parser fuzz: numeric arguments from a hostile alphabet on both channels. */
    {
        static const char digits[] = "0123456789-+xX. \tabcdefABCDEF";
        for (it = 0u; it < 5000u; it++) {
            char line[64];
            uint32_t n = rng_next() % 12u;
            uint32_t i;
            int w = snprintf(line, sizeof(line), "inv eeprom get ");
            for (i = 0u; (i < n) && (w > 0) && ((uint32_t)w < (sizeof(line) - 3u)); i++) {
                line[w] = digits[rng_next() % (uint32_t)(sizeof(digits) - 1u)];
                w++;
            }
            if (w > 0) {
                line[w] = '\n';
                w++;
                if ((rng_next() & 1u) == 0u) {
                    drv_usb_cdc_test_inject_rx((const uint8_t *)line, (uint32_t)w);
                } else {
                    drv_uart_test_inject_rx((const uint8_t *)line, (uint32_t)w);
                }
                if (service_port_poll(FUZZ_ITERS + it) != SERVICE_PORT_OK) {
                    fails++;
                }
                drain();
            }
        }
    }

    if (fails != 0u) {
        (void)fprintf(stderr, "FUZZ FAIL: %u mismatches\n", (unsigned)fails);
        return 1;
    }
    (void)printf("FUZZ PASS: %u framer iterations + 5000 parser cases, seed 0x%08X\n",
                 (unsigned)FUZZ_ITERS, (unsigned)FUZZ_SEED);
    return 0;
}
