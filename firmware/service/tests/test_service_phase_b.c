/**
 * @file test_service_phase_b.c
 * @brief WP6 Phase B tests: framer, dispatch, D7 unlock (SHA-256, rate limit,
 *        per channel), D6 session timeout, command set, QM check-in, MPU region.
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

#include "unity.h"

#include <string.h>

#include "contract_stubs.h"
#include "drv_uart.h"
#include "drv_usb_cdc.h"
#include "safety_ctrl_stub.h"
#include "service_cmds.h"
#include "service_internal.h"
#include "service_port_if.h"
#include "service_sha256.h"
#include "service_task.h"

#define TOKEN "kdi1-unlock-token-0123456789abcd"

static char s_out[2048];

static uint32_t crc32_ref(const uint8_t *d, uint32_t len)
{
    uint32_t crc = 0xFFFFFFFFu;
    uint32_t i;
    uint32_t b;

    for (i = 0u; i < len; i++) {
        crc ^= d[i];
        for (b = 0u; b < 8u; b++) {
            crc = ((crc & 1u) != 0u) ? ((crc >> 1) ^ 0xEDB88320u) : (crc >> 1);
        }
    }
    return crc ^ 0xFFFFFFFFu;
}

static void make_cfg(bsp_flash_cfg_block_t *cfg, const char *token)
{
    (void)memset(cfg, 0, sizeof(*cfg));
    cfg->magic = BSP_FLASH_CFG_MAGIC;
    cfg->version = BSP_FLASH_CFG_VERSION;
    cfg->vbat_gain_ppm = BSP_CFG_VBAT_GAIN_NOMINAL_PPM;
    cfg->can_bitrate_bps = BSP_CFG_CAN_BITRATE_DEFAULT;
    (void)service_sha256((const uint8_t *)token, (uint32_t)strlen(token), cfg->unlock_token_hash);
    cfg->crc32 = crc32_ref((const uint8_t *)cfg, BSP_CFG_CRC_PAYLOAD_BYTES);
}

static void setup_port(void)
{
    bsp_flash_cfg_block_t cfg;

    osal_stub_reset();
    supervision_stub_reset();
    telemetry_stub_reset();
    can_inv_stub_reset();
    eth_stub_reset();
    vbat_telemetry_stub_reset();
    safety_stub_reset();
    (void)drv_usb_cdc_init();
    (void)drv_uart_init();
    drv_usb_cdc_test_set_connected(true);
    TEST_ASSERT_EQUAL(SERVICE_PORT_OK, service_port_init(SERVICE_PORT_SESSION_TIMEOUT_MS));
    TEST_ASSERT_EQUAL(SERVICE_PORT_OK, service_cmds_register_all());
    make_cfg(&cfg, TOKEN);
    TEST_ASSERT_TRUE(service_port_set_config(&cfg));
    (void)drv_usb_cdc_test_take_tx(NULL, 0u);
    (void)drv_uart_test_take_tx(NULL, 0u);
    s_out[0] = '\0';
}

static const char *usb_out(void)
{
    static uint8_t buf[2048];
    uint32_t n = drv_usb_cdc_test_take_tx(buf, (uint32_t)sizeof(buf) - 1u);

    buf[n] = 0u;
    (void)memcpy(s_out, buf, n + 1u);
    return s_out;
}

static const char *uart_out(void)
{
    static uint8_t buf[2048];
    uint32_t n = drv_uart_test_take_tx(buf, (uint32_t)sizeof(buf) - 1u);

    buf[n] = 0u;
    (void)memcpy(s_out, buf, n + 1u);
    return s_out;
}

static void usb_send(const char *s, uint32_t now)
{
    drv_usb_cdc_test_inject_rx((const uint8_t *)s, (uint32_t)strlen(s));
    TEST_ASSERT_EQUAL(SERVICE_PORT_OK, service_port_poll(now));
}

static void uart_send(const char *s, uint32_t now)
{
    drv_uart_test_inject_rx((const uint8_t *)s, (uint32_t)strlen(s));
    TEST_ASSERT_EQUAL(SERVICE_PORT_OK, service_port_poll(now));
}

static bool contains(const char *hay, const char *needle)
{
    return strstr(hay, needle) != NULL;
}

static uint32_t count_lines(const char *s)
{
    uint32_t n = 0u;

    while (*s != '\0') {
        if (*s == '\n') {
            n++;
        }
        s++;
    }
    return n;
}

static void status(service_session_status_t *st)
{
    TEST_ASSERT_EQUAL(SERVICE_PORT_OK, service_port_get_session_status(st));
}

/* ---------------- SHA-256 ---------------- */

static void hex_eq(const uint8_t d[32], const char *hex)
{
    static const char digits[] = "0123456789abcdef";
    char got[65];
    uint32_t i;

    for (i = 0u; i < 32u; i++) {
        got[i * 2u] = digits[d[i] >> 4];
        got[(i * 2u) + 1u] = digits[d[i] & 0xFu];
    }
    got[64] = '\0';
    TEST_ASSERT_EQUAL_STRING(hex, got);
}

static void test_sha256_fips_kats(void)
{
    uint8_t d[32];
    const char *m448 = "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";

    TEST_ASSERT_TRUE(service_sha256(NULL, 0u, d));
    hex_eq(d, "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    TEST_ASSERT_TRUE(service_sha256((const uint8_t *)"abc", 3u, d));
    hex_eq(d, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    TEST_ASSERT_TRUE(service_sha256((const uint8_t *)m448, (uint32_t)strlen(m448), d));
    hex_eq(d, "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
}

static void test_sha256_params_and_three_blocks(void)
{
    uint8_t d[32];
    uint8_t msg[SERVICE_SHA256_MAX_MSG_BYTES];

    TEST_ASSERT_FALSE(service_sha256((const uint8_t *)"a", 1u, NULL));
    TEST_ASSERT_FALSE(service_sha256(NULL, 1u, d));
    TEST_ASSERT_FALSE(service_sha256(msg, SERVICE_SHA256_MAX_MSG_BYTES + 1u, d));
    /* 120 bytes needs three blocks (120 + 1 + pad + 8 > 128). */
    (void)memset(msg, 'a', sizeof(msg));
    TEST_ASSERT_TRUE(service_sha256(msg, 120u, d));
    TEST_ASSERT_TRUE(service_sha256(msg, SERVICE_SHA256_MAX_MSG_BYTES, d));
    /* Exactly 55 and 56 bytes exercise the one-block / two-block padding boundary. */
    TEST_ASSERT_TRUE(service_sha256(msg, 55u, d));
    TEST_ASSERT_TRUE(service_sha256(msg, 56u, d));
}

static void test_sha256_constant_time_compare(void)
{
    uint8_t a[32];
    uint8_t b[32];
    uint32_t i;

    for (i = 0u; i < 32u; i++) {
        a[i] = (uint8_t)i;
        b[i] = (uint8_t)i;
    }
    TEST_ASSERT_TRUE(service_sha256_ct_equal(a, b));
    b[0] ^= 1u;
    TEST_ASSERT_FALSE(service_sha256_ct_equal(a, b));
    b[0] ^= 1u;
    b[31] ^= 0x80u;
    TEST_ASSERT_FALSE(service_sha256_ct_equal(a, b));
    b[31] ^= 0x80u;
    b[15] ^= 0x01u;
    TEST_ASSERT_FALSE(service_sha256_ct_equal(a, b));
    TEST_ASSERT_FALSE(service_sha256_ct_equal(NULL, b));
    TEST_ASSERT_FALSE(service_sha256_ct_equal(a, NULL));
}

/* ---------------- framing ---------------- */

static void test_terminators_cr_lf_crlf_once(void)
{
    service_session_status_t st;

    setup_port();
    usb_send("status\r", 1u);
    usb_send("status\n", 2u);
    usb_send("status\r\n", 3u);
    usb_send("status\r", 4u);
    usb_send("\nstatus\n", 5u);
    status(&st);
    TEST_ASSERT_EQUAL_UINT32(5u, st.rx_lines_count);
}

static void test_empty_lines_and_whitespace(void)
{
    service_session_status_t st;

    setup_port();
    usb_send("\n\r\n   \t\n", 1u);
    status(&st);
    TEST_ASSERT_EQUAL_UINT32(3u, st.rx_lines_count);
    TEST_ASSERT_EQUAL_STRING("", usb_out());
    usb_send("\tstatus\t\r\n", 2u);
    TEST_ASSERT_TRUE(contains(usb_out(), "safety_state="));
}

static void test_line_too_long_and_bad_char(void)
{
    char big[200];
    service_session_status_t st;

    setup_port();
    (void)memset(big, 'x', sizeof(big));
    big[190] = '\n';
    big[191] = '\0';
    usb_send(big, 1u);
    TEST_ASSERT_EQUAL(SERVICE_PORT_OK, service_port_poll(1u));
    TEST_ASSERT_EQUAL(SERVICE_PORT_OK, service_port_poll(1u));
    TEST_ASSERT_TRUE(contains(usb_out(), "line too long"));
    usb_send("status\n", 2u);
    TEST_ASSERT_TRUE(contains(usb_out(), "safety_state="));

    usb_send("sta\x01tus\n", 3u);
    TEST_ASSERT_TRUE(contains(usb_out(), "invalid character"));
    usb_send("sta\x80tus\n", 4u);
    TEST_ASSERT_TRUE(contains(usb_out(), "invalid character"));

    usb_send("a b c d e f g h i\n", 5u);
    TEST_ASSERT_TRUE(contains(usb_out(), "too many arguments"));
    usb_send("nosuch\n", 6u);
    TEST_ASSERT_TRUE(contains(usb_out(), "unknown command"));
    status(&st);
    TEST_ASSERT_EQUAL_UINT32(6u, st.rx_lines_count);
}

static void test_fuzz_malformed_lines_never_crash(void)
{
    uint32_t seed = 0x12345678u;
    uint32_t i;
    uint8_t b;

    setup_port();
    for (i = 0u; i < 4000u; i++) {
        seed = (seed * 1664525u) + 1013904223u;
        b = (uint8_t)(seed >> 24);
        if ((i % 7u) == 0u) {
            b = (uint8_t)"\r\n \t"[seed % 5u];
        }
        drv_usb_cdc_test_inject_rx(&b, 1u);
        drv_uart_test_inject_rx(&b, 1u);
        if ((i % 16u) == 0u) {
            TEST_ASSERT_EQUAL(SERVICE_PORT_OK, service_port_poll(i));
            (void)usb_out();
            (void)uart_out();
        }
    }
    usb_send("\nhelp\n", 5000u);
    TEST_ASSERT_TRUE(contains(usb_out(), "help:"));
}

/* ---------------- unlock ---------------- */

static void test_unlock_success_and_window(void)
{
    service_session_status_t st;

    setup_port();
    usb_send("unlock " TOKEN "\n", 100u);
    TEST_ASSERT_TRUE(contains(usb_out(), "ok: unlocked"));
    status(&st);
    TEST_ASSERT_TRUE(st.unlocked);
    TEST_ASSERT_EQUAL_UINT32(5100u, st.unlock_expires_ms);
    TEST_ASSERT_EQUAL(SERVICE_CH_USB_CDC, st.active_channel);
    TEST_ASSERT_TRUE(safety_stub_unlocked());

    TEST_ASSERT_EQUAL(SERVICE_PORT_OK, service_port_poll(5099u));
    status(&st);
    TEST_ASSERT_TRUE(st.unlocked);
    TEST_ASSERT_EQUAL(SERVICE_PORT_OK, service_port_poll(5100u));
    status(&st);
    TEST_ASSERT_FALSE(st.unlocked);
    TEST_ASSERT_FALSE(safety_stub_unlocked());
}

static void test_unlock_wrong_token_and_no_echo(void)
{
    service_session_status_t st;

    setup_port();
    usb_send("unlock wrong-secret-xyz\n", 10u);
    TEST_ASSERT_EQUAL_STRING("err: unlock failed\r\n", usb_out());
    status(&st);
    TEST_ASSERT_FALSE(st.unlocked);
    TEST_ASSERT_EQUAL_UINT32(1u, st.auth_fail_count);

    TEST_ASSERT_EQUAL(SERVICE_PORT_ERR_PARAM, service_port_unlock(SERVICE_CH_USB_CDC, "", 0u, 11u));
    TEST_ASSERT_EQUAL(SERVICE_PORT_ERR_AUTH_FAIL,
                      service_port_unlock(SERVICE_CH_USB_CDC, TOKEN, (uint32_t)strlen(TOKEN) - 1u, 11u));
    usb_send("unlock\n", 12u);
    TEST_ASSERT_TRUE(contains(usb_out(), "usage: unlock"));
    usb_send("unlock a b\n", 13u);
    TEST_ASSERT_TRUE(contains(usb_out(), "usage: unlock"));
}

static void test_unlock_log_has_no_token(void)
{
    supervision_log_entry_t e;
    uint32_t n = 0u;

    setup_port();
    (void)supervision_log_set_level(SUPERVISION_LOG_DEBUG);
    usb_send("unlock wrong-secret-xyz\n", 10u);
    (void)usb_out();
    while (supervision_log_read(&e) == SUPERVISION_OK) {
        TEST_ASSERT_FALSE(contains(e.msg, "wrong"));
        TEST_ASSERT_FALSE(contains(e.msg, "secret"));
        TEST_ASSERT_FALSE(contains(e.msg, "xyz"));
        TEST_ASSERT_TRUE(contains(e.msg, "unlock failed"));
        n++;
    }
    TEST_ASSERT_EQUAL_UINT32(1u, n);
}

static void test_unlock_rate_limit(void)
{
    service_session_status_t st;
    uint32_t i;

    setup_port();
    for (i = 0u; i < SERVICE_UNLOCK_FAIL_LIMIT; i++) {
        TEST_ASSERT_EQUAL(SERVICE_PORT_ERR_AUTH_FAIL,
                          service_port_unlock(SERVICE_CH_USB_CDC, "bad", 3u, 100u + i));
    }
    /* Locked out: even the correct token is refused for 60 s. */
    TEST_ASSERT_EQUAL(SERVICE_PORT_ERR_LOCKED,
                      service_port_unlock(SERVICE_CH_USB_CDC, TOKEN, (uint32_t)strlen(TOKEN), 200u));
    usb_send("unlock " TOKEN "\n", 60000u + 100u - 1u + 4u);
    TEST_ASSERT_TRUE(contains(usb_out(), "locked out"));
    /* Other channel unaffected. */
    TEST_ASSERT_EQUAL(SERVICE_PORT_OK,
                      service_port_unlock(SERVICE_CH_UART3, TOKEN, (uint32_t)strlen(TOKEN), 300u));
    /* After 60 s from the 5th failure (104 + 60000) the channel accepts again. */
    TEST_ASSERT_EQUAL(SERVICE_PORT_OK,
                      service_port_unlock(SERVICE_CH_USB_CDC, TOKEN, (uint32_t)strlen(TOKEN), 104u + 60000u));
    status(&st);
    TEST_ASSERT_TRUE(st.unlocked);
}

static void test_unlock_success_resets_failure_run(void)
{
    uint32_t i;

    setup_port();
    for (i = 0u; i < 4u; i++) {
        TEST_ASSERT_EQUAL(SERVICE_PORT_ERR_AUTH_FAIL,
                          service_port_unlock(SERVICE_CH_UART3, "bad", 3u, 10u));
    }
    TEST_ASSERT_EQUAL(SERVICE_PORT_OK,
                      service_port_unlock(SERVICE_CH_UART3, TOKEN, (uint32_t)strlen(TOKEN), 11u));
    for (i = 0u; i < 4u; i++) {
        TEST_ASSERT_EQUAL(SERVICE_PORT_ERR_AUTH_FAIL,
                          service_port_unlock(SERVICE_CH_UART3, "bad", 3u, 12u));
    }
    TEST_ASSERT_EQUAL(SERVICE_PORT_OK,
                      service_port_unlock(SERVICE_CH_UART3, TOKEN, (uint32_t)strlen(TOKEN), 13u));
}

static void test_unlock_invalid_config_fail_closed(void)
{
    bsp_flash_cfg_block_t cfg;

    setup_port();
    /* CRC failure */
    make_cfg(&cfg, TOKEN);
    cfg.crc32 ^= 1u;
    TEST_ASSERT_FALSE(service_port_set_config(&cfg));
    TEST_ASSERT_EQUAL(SERVICE_PORT_ERR_AUTH_FAIL,
                      service_port_unlock(SERVICE_CH_USB_CDC, TOKEN, (uint32_t)strlen(TOKEN), 1u));
    TEST_ASSERT_FALSE(service_port_set_config(NULL));

    /* magic / version mismatch */
    make_cfg(&cfg, TOKEN);
    cfg.magic ^= 1u;
    cfg.crc32 = crc32_ref((const uint8_t *)&cfg, BSP_CFG_CRC_PAYLOAD_BYTES);
    TEST_ASSERT_FALSE(service_port_set_config(&cfg));
    make_cfg(&cfg, TOKEN);
    cfg.version = 2u;
    cfg.crc32 = crc32_ref((const uint8_t *)&cfg, BSP_CFG_CRC_PAYLOAD_BYTES);
    TEST_ASSERT_FALSE(service_port_set_config(&cfg));

    /* erased hash: all 0xFF, CRC valid */
    make_cfg(&cfg, TOKEN);
    (void)memset(cfg.unlock_token_hash, 0xFF, sizeof(cfg.unlock_token_hash));
    cfg.crc32 = crc32_ref((const uint8_t *)&cfg, BSP_CFG_CRC_PAYLOAD_BYTES);
    TEST_ASSERT_TRUE(service_port_set_config(&cfg));
    TEST_ASSERT_EQUAL(SERVICE_PORT_ERR_AUTH_FAIL,
                      service_port_unlock(SERVICE_CH_USB_CDC, TOKEN, (uint32_t)strlen(TOKEN), 2u));

    /* hash with one 0xFF byte is not erased */
    make_cfg(&cfg, TOKEN);
    cfg.unlock_token_hash[5] = 0xFFu;
    cfg.crc32 = crc32_ref((const uint8_t *)&cfg, BSP_CFG_CRC_PAYLOAD_BYTES);
    TEST_ASSERT_TRUE(service_port_set_config(&cfg));
    TEST_ASSERT_EQUAL(SERVICE_PORT_ERR_AUTH_FAIL,
                      service_port_unlock(SERVICE_CH_USB_CDC, TOKEN, (uint32_t)strlen(TOKEN), 3u));
}

static void test_lv_on_requires_unlock_same_channel(void)
{
    service_session_status_t st;

    setup_port();
    usb_send("lv on\n", 1u);
    TEST_ASSERT_TRUE(contains(usb_out(), "locked"));
    TEST_ASSERT_EQUAL_UINT32(0u, safety_stub_enable_count());

    usb_send("unlock " TOKEN "\n", 10u);
    (void)usb_out();
    uart_send("lv on\n", 20u);
    TEST_ASSERT_TRUE(contains(uart_out(), "locked"));
    TEST_ASSERT_EQUAL_UINT32(0u, safety_stub_enable_count());

    usb_send("lv on\n", 30u);
    TEST_ASSERT_TRUE(contains(usb_out(), "lv enable requested"));
    TEST_ASSERT_EQUAL_UINT32(1u, safety_stub_enable_count());
    status(&st);
    TEST_ASSERT_FALSE(st.unlocked); /* consumed */

    /* window expired */
    safety_stub_set_state(SAFETY_STATE_SAFE_OFF);
    uart_send("unlock " TOKEN "\n", 100u);
    (void)uart_out();
    uart_send("lv on\n", 5100u);
    TEST_ASSERT_TRUE(contains(uart_out(), "locked"));
}

static void test_new_channel_unlock_invalidates_other(void)
{
    service_session_status_t st;

    setup_port();
    usb_send("unlock " TOKEN "\n", 10u);
    (void)usb_out();
    uart_send("unlock " TOKEN "\n", 20u);
    (void)uart_out();
    status(&st);
    TEST_ASSERT_TRUE(st.unlocked);
    TEST_ASSERT_EQUAL(SERVICE_CH_UART3, st.active_channel);
    usb_send("lv on\n", 30u);
    TEST_ASSERT_TRUE(contains(usb_out(), "locked"));
    uart_send("lv on\n", 31u);
    TEST_ASSERT_TRUE(contains(uart_out(), "lv enable requested"));
}

static void test_disconnect_and_timeout_clear_unlock(void)
{
    service_session_status_t st;

    setup_port();
    TEST_ASSERT_EQUAL(SERVICE_PORT_OK, service_port_poll(1u));
    usb_send("unlock " TOKEN "\n", 2u);
    (void)usb_out();
    drv_usb_cdc_test_set_connected(false);
    TEST_ASSERT_EQUAL(SERVICE_PORT_OK, service_port_poll(3u));
    status(&st);
    TEST_ASSERT_FALSE(st.unlocked);
    TEST_ASSERT_FALSE(st.usb_connected);
    drv_usb_cdc_test_set_connected(true);
    TEST_ASSERT_EQUAL(SERVICE_PORT_OK, service_port_poll(4u));

    /* session timeout clears unlock */
    usb_send("unlock " TOKEN "\n", 10u);
    usb_send("lv on\n", 11u);
    (void)usb_out();
    usb_send("unlock " TOKEN "\n", 12u);
    (void)usb_out();
    status(&st);
    TEST_ASSERT_TRUE(st.unlocked);
    /* The accepted "unlock" at 12 refreshed the session, so timeout is at 30012. */
    TEST_ASSERT_EQUAL(SERVICE_PORT_OK, service_port_poll(12u + 30000u));
    status(&st);
    TEST_ASSERT_TRUE(st.session_timed_out);
    TEST_ASSERT_FALSE(st.unlocked);
    TEST_ASSERT_TRUE(safety_stub_disable_count() >= 1u);
}

static void test_session_refresh_accepted_only(void)
{
    service_session_status_t st;

    setup_port();
    usb_send("unlock " TOKEN "\n", 0u);
    usb_send("lv on\n", 0u);
    (void)usb_out();
    usb_send("bogus\n", 20000u);
    usb_send("lv maybe\n", 20000u);
    (void)usb_out();
    uart_send("status\n", 25000u); /* other channel does not refresh */
    (void)uart_out();
    status(&st);
    TEST_ASSERT_EQUAL_UINT32(0u, st.last_rx_ms);
    usb_send("status\n", 25000u);
    (void)usb_out();
    status(&st);
    TEST_ASSERT_EQUAL_UINT32(25000u, st.last_rx_ms);
    TEST_ASSERT_EQUAL(SERVICE_PORT_OK, service_port_poll(54999u));
    status(&st);
    TEST_ASSERT_FALSE(st.session_timed_out);
    TEST_ASSERT_EQUAL(SERVICE_PORT_OK, service_port_poll(55000u));
    status(&st);
    TEST_ASSERT_TRUE(st.session_timed_out);
}

static void test_session_ends_when_lv_off(void)
{
    service_session_status_t st;
    uint32_t disables;

    setup_port();
    usb_send("unlock " TOKEN "\n", 0u);
    usb_send("lv on\n", 0u);
    usb_send("lv off\n", 1u);
    (void)usb_out();
    disables = safety_stub_disable_count();
    TEST_ASSERT_EQUAL(SERVICE_PORT_OK, service_port_poll(40000u));
    TEST_ASSERT_EQUAL_UINT32(disables, safety_stub_disable_count());
    status(&st);
    TEST_ASSERT_FALSE(st.session_timed_out);
}

/* ---------------- commands ---------------- */

static void test_help_info_status_gpio(void)
{
    telemetry_snapshot_t snap;

    setup_port();
    (void)memset(&snap, 0, sizeof(snap));
    snap.uptime_ms = 1234u;
    snap.reset_reason_mask = 5u;
    snap.ext_gpio_raw_mask = 0xFFu;
    telemetry_stub_set_snapshot(&snap);
    /* help output exceeds the 512-byte TX ring, so the tail is dropped by the driver. */
    usb_send("help\n", 1u);
    {
        const char *o = usb_out();
        TEST_ASSERT_TRUE(contains(o, "help: list commands"));
        TEST_ASSERT_TRUE(contains(o, "reboot: software reset"));
        TEST_ASSERT_EQUAL_UINT32(14u, service_port_cmd_count());
    }
    usb_send("info\n", 2u);
    TEST_ASSERT_TRUE(contains(usb_out(), "uptime_ms=1234 reset_reason=5"));
    usb_send("status\n", 3u);
    TEST_ASSERT_TRUE(contains(usb_out(), "safety_state="));
    usb_send("gpio\n", 4u);
    TEST_ASSERT_TRUE(contains(usb_out(), "gpio raw=7"));
    usb_send("help x\ninfo x\nstatus x\ngpio x\n", 5u);
    TEST_ASSERT_EQUAL_UINT32(4u, count_lines(usb_out()));
}

static void test_inv_commands(void)
{
    can_inv_snapshot_t snap;

    setup_port();
    usb_send("inv eeprom set 1 2\n", 1u);
    TEST_ASSERT_EQUAL_STRING("err: unknown command\r\n", usb_out());
    usb_send("inv cmd torque 5\ninv cmd vel 5\ninv cmd velocity 5\n", 2u);
    TEST_ASSERT_EQUAL_UINT32(3u, count_lines(usb_out()));
    usb_send("inv cmd disable\n", 3u);
    TEST_ASSERT_TRUE(contains(usb_out(), "disable requested"));
    TEST_ASSERT_EQUAL_UINT32(1u, can_inv_stub_disable_count());
    usb_send("inv cmd clear\n", 4u);
    TEST_ASSERT_TRUE(contains(usb_out(), "refused"));
    (void)memset(&snap, 0, sizeof(snap));
    snap.inv_state = CAN_INV_STATE_FAULTED;
    can_inv_stub_set_snapshot(&snap);
    usb_send("inv cmd clear\n", 5u);
    TEST_ASSERT_TRUE(contains(usb_out(), "clear faults requested"));
    TEST_ASSERT_EQUAL_UINT32(1u, can_inv_stub_clear_faults_count());
    usb_send("inv cmd bogus\n", 6u);
    TEST_ASSERT_TRUE(contains(usb_out(), "unknown command"));

    usb_send("inv eeprom get 3\n", 7u);
    TEST_ASSERT_TRUE(contains(usb_out(), "eeprom read failed"));
    snap.inv_state = CAN_INV_STATE_READY_TO_SWITCH;
    can_inv_stub_set_snapshot(&snap);
    can_inv_stub_set_eeprom_value(-42, CAN_INV_OK);
    usb_send("inv eeprom get 3\n", 8u);
    TEST_ASSERT_TRUE(contains(usb_out(), "eeprom 3 = -42"));
    can_inv_stub_set_eeprom_value(7, CAN_INV_OK);
    usb_send("inv eeprom get 3\n", 9u);
    TEST_ASSERT_TRUE(contains(usb_out(), "eeprom 3 = 7"));
    can_inv_stub_set_eeprom_value(7, CAN_INV_ERR_TIMEOUT);
    usb_send("inv eeprom get 3\n", 10u);
    TEST_ASSERT_TRUE(contains(usb_out(), "eeprom read failed"));
    usb_send("inv eeprom get 256\ninv eeprom get x\ninv eeprom get\ninv\ninv foo\n", 11u);
    TEST_ASSERT_EQUAL_UINT32(5u, count_lines(usb_out()));
}

static void test_can_commands(void)
{
    setup_port();
    usb_send("can stats\n", 1u);
    TEST_ASSERT_TRUE(contains(usb_out(), "bitrate="));
    usb_send("can config 250000 classic\n", 2u);
    TEST_ASSERT_TRUE(contains(usb_out(), "ok: can config applied"));
    usb_send("can config 1000000 fd\n", 3u);
    TEST_ASSERT_TRUE(contains(usb_out(), "ok: can config applied"));
    usb_send("can config 333 classic\n", 4u);
    TEST_ASSERT_TRUE(contains(usb_out(), "rejected"));
    usb_send("can config x classic\ncan config 500000 usb\ncan config 500000\ncan\ncan foo\n", 5u);
    TEST_ASSERT_EQUAL(SERVICE_PORT_OK, service_port_poll(5u));
    TEST_ASSERT_EQUAL_UINT32(5u, count_lines(usb_out()));
    safety_stub_set_state(SAFETY_STATE_LV_ON);
    usb_send("can config 500000 classic\n", 6u);
    TEST_ASSERT_TRUE(contains(usb_out(), "LV feed not off"));
}

static void test_vbat_cal(void)
{
    vbat_telemetry_snapshot_t snap;

    setup_port();
    (void)memset(&snap, 0, sizeof(snap));
    snap.valid = true;
    snap.vbat_median_mv = 12000u;
    snap.gain_ppm = 1000000u;
    vbat_telemetry_stub_set_snapshot(&snap);
    usb_send("vbat cal 12000\n", 1u);
    TEST_ASSERT_TRUE(contains(usb_out(), "ok: vbat gain_ppm="));
    usb_send("vbat cal 0\nvbat cal x\nvbat\nvbat foo 1\nvbat cal 99999999999\n", 2u);
    TEST_ASSERT_EQUAL_UINT32(5u, count_lines(usb_out()));

    vbat_telemetry_stub_set_safety_state(TELEMETRY_SAFETY_STATE_LV_ON);
    usb_send("vbat cal 12000\n", 3u);
    TEST_ASSERT_EQUAL_STRING("refused: LV feed not off\r\n", usb_out());
    vbat_telemetry_stub_set_safety_state(TELEMETRY_SAFETY_STATE_SAFE_OFF);
    snap.valid = false;
    vbat_telemetry_stub_set_snapshot(&snap);
    usb_send("vbat cal 12000\n", 4u);
    TEST_ASSERT_TRUE(contains(usb_out(), "calibration failed"));
}

static void test_phy_log_reboot_dfu_fault_lv(void)
{
    setup_port();
    /* phy dump output exceeds the 512-byte TX ring, so the tail is dropped. */
    usb_send("phy dump\n", 1u);
    {
        const char *o = usb_out();
        TEST_ASSERT_TRUE(contains(o, "reg 0 = 0x"));
        TEST_ASSERT_TRUE(count_lines(o) >= 28u);
        TEST_ASSERT_FALSE(contains(o, "phy read failed"));
    }
    eth_stub_set_reg_value(0x1234u, ETH_IF_ERR_MDIO_TIMEOUT);
    usb_send("phy dump\n", 2u);
    TEST_ASSERT_TRUE(contains(usb_out(), "phy read failed"));
    eth_stub_set_reg_value(0x2000u, ETH_IF_OK);
    usb_send("phy role leader\nphy role follower\n", 3u);
    TEST_ASSERT_EQUAL_UINT32(2u, count_lines(usb_out()));
    usb_send("phy role x\nphy\nphy foo\n", 4u);
    TEST_ASSERT_EQUAL_UINT32(3u, count_lines(usb_out()));

    usb_send("log level 3\nlog level 4\nlog level x\nlog\nlog foo 1\n", 5u);
    TEST_ASSERT_EQUAL_UINT32(5u, count_lines(usb_out()));

    usb_send("reboot\n", 6u);
    TEST_ASSERT_TRUE(contains(usb_out(), "reboot requested"));
    usb_send("reboot now\n", 7u);
    TEST_ASSERT_TRUE(contains(usb_out(), "usage: reboot"));
    usb_send("dfu\n", 8u);
    TEST_ASSERT_TRUE(contains(usb_out(), "dfu unsupported"));

    usb_send("fault clear\n", 9u);
    TEST_ASSERT_TRUE(contains(usb_out(), "fault clear requested"));
    TEST_ASSERT_EQUAL_UINT32(1u, safety_stub_clear_count());
    safety_stub_set_results(true, true, false);
    usb_send("fault clear\nfault\nfault set\n", 10u);
    TEST_ASSERT_EQUAL_UINT32(3u, count_lines(usb_out()));

    safety_stub_set_results(true, true, true);
    usb_send("lv off\n", 11u);
    TEST_ASSERT_TRUE(contains(usb_out(), "lv disable requested"));
    safety_stub_set_results(false, false, true);
    usb_send("lv off\n", 12u);
    TEST_ASSERT_TRUE(contains(usb_out(), "lv disable refused"));
    usb_send("lv\nlv maybe\n", 13u);
    TEST_ASSERT_EQUAL_UINT32(2u, count_lines(usb_out()));

    usb_send("unlock " TOKEN "\n", 14u);
    (void)usb_out();
    safety_stub_set_results(false, true, true);
    usb_send("lv on\n", 15u);
    TEST_ASSERT_TRUE(contains(usb_out(), "lv enable refused"));
}

static void reboot_hook(void);

static uint32_t s_reboot_calls;

static void reboot_hook(void)
{
    s_reboot_calls++;
}

static void test_reboot_hook_called(void)
{
    setup_port();
    s_reboot_calls = 0u;
    service_port_set_reboot_hook(reboot_hook);
    usb_send("reboot\n", 1u);
    TEST_ASSERT_EQUAL_UINT32(1u, s_reboot_calls);
    service_port_set_reboot_hook(NULL);
    (void)usb_out();
}

static void test_uart_channel_replies_and_lv_states(void)
{
    setup_port();
    uart_send("status\n", 1u);
    TEST_ASSERT_TRUE(contains(uart_out(), "safety_state="));
    safety_stub_set_state(SAFETY_STATE_STANDBY_LV_OFF);
    uart_send("can config 500000 classic\n", 2u);
    TEST_ASSERT_TRUE(contains(uart_out(), "ok: can config applied"));
    safety_stub_set_state(SAFETY_STATE_FAULT_OFF);
    uart_send("can config 500000 classic\n", 3u);
    TEST_ASSERT_TRUE(contains(uart_out(), "ok: can config applied"));
    safety_stub_set_state(SAFETY_STATE_SHUTDOWN);
    uart_send("can config 500000 classic\n", 4u);
    TEST_ASSERT_TRUE(contains(uart_out(), "LV feed not off"));
    safety_stub_set_state(SAFETY_STATE_LV_ENABLING);
    uart_send("can config 500000 classic\n", 5u);
    TEST_ASSERT_TRUE(contains(uart_out(), "LV feed not off"));
}

static void test_internal_null_and_bounds(void)
{
    setup_port();
    TEST_ASSERT_NULL(service_port_cmd_at(100u));
    TEST_ASSERT_NOT_NULL(service_port_cmd_at(0u));
    TEST_ASSERT_FALSE(service_port_channel_unlocked((service_channel_t)9));
    service_port_session_start((service_channel_t)9);
    service_reply(SERVICE_CH_USB_CDC, NULL, "x");
    service_reply(SERVICE_CH_USB_CDC, NULL, NULL);
    TEST_ASSERT_FALSE(service_port_request_reboot());
}

static void test_tx_full_drops_reply(void)
{
    static uint8_t big[DRV_USB_CDC_RING_BYTES];
    uint32_t n = 0u;

    setup_port();
    TEST_ASSERT_EQUAL(DRV_USB_CDC_OK, drv_usb_cdc_write(big, DRV_USB_CDC_RING_BYTES, &n));
    usb_send("status\n", 1u);
    TEST_ASSERT_EQUAL(DRV_UART_OK, drv_uart_write(big, DRV_UART_RING_BYTES, &n));
    uart_send("status\n", 2u);
}

static void test_mpu_region_params(void)
{
    service_task_mpu_region_t r;

    TEST_ASSERT_FALSE(service_task_get_usb_mpu_region(NULL));
    TEST_ASSERT_TRUE(service_task_get_usb_mpu_region(&r));
    TEST_ASSERT_EQUAL_UINT32(DRV_USB_CDC_MPU_REGION_BYTES, r.size_bytes);
    TEST_ASSERT_EQUAL_UINT32(0u, (uint32_t)(r.base & (r.size_bytes - 1u)));
    TEST_ASSERT_EQUAL_UINT32(0u, r.size_bytes & (r.size_bytes - 1u));
    TEST_ASSERT_TRUE(r.read_write);
    TEST_ASSERT_TRUE(r.execute_never);
    TEST_ASSERT_EQUAL_PTR(drv_usb_cdc_buf_base(), (const void *)r.base);
}

static void test_qm_checkin_each_cycle(void)
{
    setup_port();
    supervision_stub_reset();
    service_task_entry(NULL);
    service_task_entry(NULL);
    TEST_ASSERT_EQUAL_UINT32(2u, supervision_stub_qm_checkin_count(SUPERVISION_QM_TASK_SERVICE));
    TEST_ASSERT_EQUAL_UINT32(1000u, SUPERVISION_QM_DEADLINE_MS);
}


static service_port_status_t null_help_handler(service_channel_t ch, uint32_t argc,
                                               const char * const *argv, service_write_fn_t write)
{
    (void)ch;
    (void)argc;
    (void)argv;
    (void)write;
    return SERVICE_PORT_OK;
}

static void test_coverage_edges(void)
{
    static const service_cmd_desc_t nohelp = { "nohelp", NULL, null_help_handler };
    uint8_t small[4];
    service_session_status_t st;
    uint32_t i;

    setup_port();
    TEST_ASSERT_EQUAL(SERVICE_PORT_OK, service_port_register_cmd(&nohelp));
    usb_send("help\n", 1u);
    (void)usb_out(); /* listed last; help output exceeds the TX ring */

    /* UART lockout path */
    for (i = 0u; i < SERVICE_UNLOCK_FAIL_LIMIT; i++) {
        TEST_ASSERT_EQUAL(SERVICE_PORT_ERR_AUTH_FAIL,
                          service_port_unlock(SERVICE_CH_UART3, "bad", 3u, 10u));
    }
    uart_send("unlock " TOKEN "\n", 11u);
    TEST_ASSERT_TRUE(contains(uart_out(), "locked out"));

    /* Numeric overflow and 11-digit inputs */
    usb_send("vbat cal 4294967296\nvbat cal 99999999999\ninv eeprom get 4294967296\n", 12u);
    TEST_ASSERT_EQUAL(SERVICE_PORT_OK, service_port_poll(12u));
    TEST_ASSERT_EQUAL_UINT32(3u, count_lines(usb_out()));

    /* Torque rejection without extra argument */
    usb_send("inv cmd torque\ninv cmd vel\n", 13u);
    TEST_ASSERT_TRUE(contains(usb_out(), "torque/velocity"));

    /* Partial TX capture */
    usb_send("status\n", 14u);
    TEST_ASSERT_TRUE(drv_usb_cdc_test_take_tx(small, 2u) == 2u);
    uart_send("status\n", 15u);
    TEST_ASSERT_TRUE(drv_uart_test_take_tx(small, 2u) == 2u);
    TEST_ASSERT_EQUAL_UINT32(0u, drv_usb_cdc_test_take_tx(NULL, 4u));
    TEST_ASSERT_EQUAL_UINT32(0u, drv_uart_test_take_tx(NULL, 4u));

    /* Session timeout while LV is enabling */
    usb_send("unlock " TOKEN "\n", 100u);
    usb_send("lv on\n", 101u);
    (void)usb_out();
    safety_stub_set_state(SAFETY_STATE_LV_ENABLING);
    TEST_ASSERT_EQUAL(SERVICE_PORT_OK, service_port_poll(101u + 30000u));
    status(&st);
    TEST_ASSERT_TRUE(st.session_timed_out);

    /* More condition outcomes */
    usb_send("inv eeprom\ninv eeprom get\ninv eeprom foo 1\ninv eeprom set\n", 20u);
    TEST_ASSERT_EQUAL(SERVICE_PORT_OK, service_port_poll(20u));
    (void)usb_out();
    usb_send("can config 500000\nphy role\nvbat cal -5\nunlock " , 21u);
    usb_send("0123456789abcdef0123456789abcdef0123\n", 21u);
    (void)usb_out();
    usb_send("inv foo bar baz\ncan foo bar baz\nphy foo bar\nvbat cal 00000000001\n", 21u);
    TEST_ASSERT_EQUAL(SERVICE_PORT_OK, service_port_poll(21u));
    TEST_ASSERT_EQUAL(SERVICE_PORT_OK, service_port_poll(21u));
    (void)usb_out();
    usb_send("status\n", 22u);
    TEST_ASSERT_EQUAL_UINT32(0u, drv_usb_cdc_test_take_tx(NULL, 4u));
    uart_send("status\n", 23u);
    TEST_ASSERT_EQUAL_UINT32(0u, drv_uart_test_take_tx(NULL, 4u));

    /* Handler returns OK without marking the line accepted. */
    {
        static const service_cmd_desc_t quiet = { "quiet", "no mark", null_help_handler };
        TEST_ASSERT_EQUAL(SERVICE_PORT_OK, service_port_register_cmd(&quiet));
        usb_send("unlock " TOKEN "\n", 30u);
        usb_send("lv on\n", 31u);
        usb_send("quiet\n", 32u);
        (void)usb_out();
        status(&st);
        TEST_ASSERT_EQUAL_UINT32(31u, st.last_rx_ms);
    }

    /* MPU misalignment refusal blocks task start */
    service_task_test_force_misaligned(true);
    TEST_ASSERT_EQUAL(OSAL_ERR_PARAM, service_task_start());
    service_task_test_force_misaligned(false);
    TEST_ASSERT_EQUAL(OSAL_OK, service_task_start());
}


/* ---------------- review fixes ---------------- */

static void test_review_register_cmd_names(void)
{
    static char n32[33];
    static char nonprint[] = { 'a', (char)0x01, 'b', '\0' };
    static char withspace[] = "a b";
    static char high[] = { 'a', (char)0xC3, '\0' };
    static const service_cmd_desc_t ok31 = { "abcdefghijklmnopqrstuvwxyz01234", NULL, null_help_handler };
    service_cmd_desc_t d;

    setup_port();
    (void)memset(n32, 'a', 32u);
    n32[32] = '\0';
    d.help = NULL;
    d.handler = null_help_handler;
    d.name = n32;
    TEST_ASSERT_EQUAL(SERVICE_PORT_ERR_PARAM, service_port_register_cmd(&d));
    d.name = "";
    TEST_ASSERT_EQUAL(SERVICE_PORT_ERR_PARAM, service_port_register_cmd(&d));
    d.name = nonprint;
    TEST_ASSERT_EQUAL(SERVICE_PORT_ERR_PARAM, service_port_register_cmd(&d));
    d.name = withspace;
    TEST_ASSERT_EQUAL(SERVICE_PORT_ERR_PARAM, service_port_register_cmd(&d));
    d.name = high;
    TEST_ASSERT_EQUAL(SERVICE_PORT_ERR_PARAM, service_port_register_cmd(&d));
    TEST_ASSERT_EQUAL(SERVICE_PORT_OK, service_port_register_cmd(&ok31));
}

static void test_review_status_pre_init_and_seqlock(void)
{
    service_session_status_t st;

    setup_port();
    service_port_test_set_initialized(false);
    TEST_ASSERT_EQUAL(SERVICE_PORT_ERR_PARAM, service_port_get_session_status(&st));
    TEST_ASSERT_EQUAL(SERVICE_PORT_ERR_PARAM, service_port_get_session_status(NULL));
    service_port_test_set_initialized(true);
    TEST_ASSERT_EQUAL(SERVICE_PORT_OK, service_port_get_session_status(&st));

    /* Writer stuck mid-update (odd sequence): bounded retries, then ERR_IO. */
    service_port_test_set_seq_odd();
    TEST_ASSERT_EQUAL(SERVICE_PORT_ERR_IO, service_port_get_session_status(&st));
    setup_port();
    service_port_test_tear_seq(true);
    TEST_ASSERT_EQUAL(SERVICE_PORT_ERR_IO, service_port_get_session_status(&st));
    service_port_test_tear_seq(false);
    setup_port(); /* re-init republishes an even sequence */
}

static void test_review_auth_fail_count_saturates(void)
{
    service_session_status_t st;

    setup_port();
    service_port_test_set_auth_fail_count(0xFFFFFFFFu);
    TEST_ASSERT_EQUAL(SERVICE_PORT_ERR_AUTH_FAIL,
                      service_port_unlock(SERVICE_CH_USB_CDC, "bad", 3u, 5u));
    TEST_ASSERT_EQUAL(SERVICE_PORT_OK, service_port_get_session_status(&st));
    TEST_ASSERT_EQUAL_UINT32(0xFFFFFFFFu, st.auth_fail_count);
}

static void test_review_zero_hash_fail_closed(void)
{
    bsp_flash_cfg_block_t cfg;

    setup_port();
    make_cfg(&cfg, TOKEN);
    (void)memset(cfg.unlock_token_hash, 0x00, sizeof(cfg.unlock_token_hash));
    cfg.crc32 = crc32_ref((const uint8_t *)&cfg, BSP_CFG_CRC_PAYLOAD_BYTES);
    TEST_ASSERT_TRUE(service_port_set_config(&cfg));
    TEST_ASSERT_EQUAL(SERVICE_PORT_ERR_AUTH_FAIL,
                      service_port_unlock(SERVICE_CH_USB_CDC, TOKEN, (uint32_t)strlen(TOKEN), 2u));
}

static void test_review_lockout_survives_reconnect_and_switch(void)
{
    uint32_t i;

    setup_port();
    for (i = 0u; i < SERVICE_UNLOCK_FAIL_LIMIT; i++) {
        TEST_ASSERT_EQUAL(SERVICE_PORT_ERR_AUTH_FAIL,
                          service_port_unlock(SERVICE_CH_USB_CDC, "bad", 3u, 10u + i));
    }
    /* USB disconnect and reconnect */
    drv_usb_cdc_test_set_connected(false);
    TEST_ASSERT_EQUAL(SERVICE_PORT_OK, service_port_poll(20u));
    drv_usb_cdc_test_set_connected(true);
    TEST_ASSERT_EQUAL(SERVICE_PORT_OK, service_port_poll(21u));
    TEST_ASSERT_EQUAL(SERVICE_PORT_ERR_LOCKED,
                      service_port_unlock(SERVICE_CH_USB_CDC, TOKEN, (uint32_t)strlen(TOKEN), 22u));
    /* Channel switch: UART is independent, USB stays locked */
    TEST_ASSERT_EQUAL(SERVICE_PORT_OK,
                      service_port_unlock(SERVICE_CH_UART3, TOKEN, (uint32_t)strlen(TOKEN), 23u));
    TEST_ASSERT_EQUAL(SERVICE_PORT_ERR_LOCKED,
                      service_port_unlock(SERVICE_CH_USB_CDC, TOKEN, (uint32_t)strlen(TOKEN), 24u));
    /* After 60 s the lockout expires */
    TEST_ASSERT_EQUAL(SERVICE_PORT_OK, service_port_poll(10u + SERVICE_UNLOCK_LOCKOUT_MS + 10u));
    TEST_ASSERT_EQUAL(SERVICE_PORT_OK,
                      service_port_unlock(SERVICE_CH_USB_CDC, TOKEN, (uint32_t)strlen(TOKEN),
                                          10u + SERVICE_UNLOCK_LOCKOUT_MS + 11u));
}

static void test_review_parser_numeric_rules(void)
{
    setup_port();
    usb_send("inv eeprom get 01\ninv eeprom get +1\ninv eeprom get -1\ninv eeprom get 0x1\ninv eeprom get 1x\n", 1u);
    TEST_ASSERT_EQUAL(SERVICE_PORT_OK, service_port_poll(1u));
    TEST_ASSERT_FALSE(contains(usb_out(), "eeprom 0"));
    usb_send("inv eeprom get 0\n", 2u);
    TEST_ASSERT_FALSE(contains(usb_out(), "usage: inv eeprom get"));
    usb_send("INV EEPROM GET 0\nInv eeprom get 0\n", 3u);
    TEST_ASSERT_EQUAL(SERVICE_PORT_OK, service_port_poll(3u));
    TEST_ASSERT_FALSE(contains(usb_out(), "eeprom 0"));
}

static void test_review_split_crlf_and_overlong(void)
{
    service_session_status_t st;
    uint32_t before;
    static uint8_t big[SERVICE_PORT_MAX_LINE_BYTES + 8u];

    setup_port();
    status(&st);
    before = st.rx_lines_count;
    drv_usb_cdc_test_inject_rx((const uint8_t *)"status\r", 7u);
    TEST_ASSERT_EQUAL(SERVICE_PORT_OK, service_port_poll(1u));
    drv_usb_cdc_test_inject_rx((const uint8_t *)"\nstatus\n", 8u);
    TEST_ASSERT_EQUAL(SERVICE_PORT_OK, service_port_poll(2u));
    status(&st);
    TEST_ASSERT_EQUAL_UINT32(before + 2u, st.rx_lines_count);
    (void)usb_out();

    /* Overlong line: a bare CR ends the discard, and the CRLF after it is one terminator. */
    (void)memset(big, 'a', sizeof(big));
    big[sizeof(big) - 3u] = '\r';
    big[sizeof(big) - 2u] = '\n';
    big[sizeof(big) - 1u] = '\r';
    drv_usb_cdc_test_inject_rx(big, (uint32_t)sizeof(big));
    TEST_ASSERT_EQUAL(SERVICE_PORT_OK, service_port_poll(3u));
    TEST_ASSERT_EQUAL(SERVICE_PORT_OK, service_port_poll(3u));
    TEST_ASSERT_EQUAL(SERVICE_PORT_OK, service_port_poll(3u));
    status(&st);
    TEST_ASSERT_EQUAL_UINT32(before + 4u, st.rx_lines_count);
    TEST_ASSERT_TRUE(contains(usb_out(), "line too long"));
}

static void test_review_eeprom_set_generic_reply(void)
{
    setup_port();
    usb_send("inv eeprom set 1 2\n", 1u);
    TEST_ASSERT_EQUAL_STRING("err: unknown command\r\n", usb_out());
    usb_send("nosuch\n", 2u);
    TEST_ASSERT_EQUAL_STRING("err: unknown command\r\n", usb_out());
}

static void test_review_rx_overrun_saturates_and_rings_wrap(void)
{
    static uint8_t flood[DRV_USB_CDC_RING_BYTES + 16u];
    uint8_t out[DRV_USB_CDC_RING_BYTES];
    uint32_t before;

    setup_port();
    (void)memset(flood, 'z', sizeof(flood));
    before = drv_usb_cdc_rx_overrun_count();
    drv_usb_cdc_test_inject_rx(flood, (uint32_t)sizeof(flood));
    TEST_ASSERT_TRUE(drv_usb_cdc_rx_overrun_count() > before);
    drv_usb_cdc_test_set_rx_overruns(0xFFFFFFFFu);
    drv_usb_cdc_test_inject_rx(flood, (uint32_t)sizeof(flood));
    TEST_ASSERT_EQUAL_UINT32(0xFFFFFFFFu, drv_usb_cdc_rx_overrun_count());

    before = drv_uart_rx_overrun_count();
    drv_uart_test_inject_rx(flood, (uint32_t)sizeof(flood));
    TEST_ASSERT_TRUE(drv_uart_rx_overrun_count() > before);
    drv_uart_test_set_rx_overruns(0xFFFFFFFFu);
    drv_uart_test_inject_rx(flood, (uint32_t)sizeof(flood));
    TEST_ASSERT_EQUAL_UINT32(0xFFFFFFFFu, drv_uart_rx_overrun_count());

    /* Drain RX so later tests start clean. */
    {
        uint32_t k;
        for (k = 0u; k < 20u; k++) {
            (void)service_port_poll(4u);
        }
    }
    (void)usb_out();
    (void)uart_out();

    /* Circular TX wrap: fill, drain part, write again across the end. */
    {
        uint32_t k;
        for (k = 0u; k < 6u; k++) {
            usb_send("status\n", 5u + k);
            TEST_ASSERT_TRUE(drv_usb_cdc_test_take_tx(out, 7u) > 0u);
            (void)usb_out();
            uart_send("status\n", 5u + k);
            TEST_ASSERT_TRUE(drv_uart_test_take_tx(out, 7u) > 0u);
            (void)uart_out();
        }
    }
}

static void test_review_name_equal_bound(void)
{
    static char a[SERVICE_PORT_MAX_LINE_BYTES];
    static char b[SERVICE_PORT_MAX_LINE_BYTES];

    (void)memset(a, 'q', sizeof(a));
    (void)memset(b, 'q', sizeof(b));
    TEST_ASSERT_FALSE(service_port_test_name_equal(a, b));
    TEST_ASSERT_TRUE(service_port_test_name_equal("ab", "ab"));
}

static void test_review_mpu_attributes(void)
{
    service_task_mpu_region_t r;

    TEST_ASSERT_TRUE(service_task_get_usb_mpu_region(&r));
    TEST_ASSERT_EQUAL_UINT8(1u, r.tex);
    TEST_ASSERT_FALSE(r.cacheable);
    TEST_ASSERT_FALSE(r.bufferable);
    TEST_ASSERT_TRUE(r.shareable);
    TEST_ASSERT_EQUAL_UINT32(0u, (uint32_t)(r.base & (uintptr_t)(r.size_bytes - 1u)));
}

static void test_service_init_single_entry(void)
{
    osal_stub_reset();
    /* Rejected after the scheduler started; nothing is initialised. */
    osal_stub_set_scheduler_started(true);
    TEST_ASSERT_EQUAL(SERVICE_PORT_ERR_PARAM, service_init());
    osal_stub_set_scheduler_started(false);

    /* Task creation refused (misaligned USB region): error, and the attempt is consumed. */
    service_task_test_force_misaligned(true);
    TEST_ASSERT_EQUAL(SERVICE_PORT_ERR_IO, service_init());
    service_task_test_force_misaligned(false);
    TEST_ASSERT_EQUAL(SERVICE_PORT_ERR_PARAM, service_init());
    service_test_reset_init();

    TEST_ASSERT_EQUAL(SERVICE_PORT_OK, service_init());
    /* Once only. */
    TEST_ASSERT_EQUAL(SERVICE_PORT_ERR_PARAM, service_init());
    /* Built-in commands are registered by service_init. */
    drv_usb_cdc_test_set_connected(true);
    drv_usb_cdc_test_inject_rx((const uint8_t *)"help\n", 5u);
    TEST_ASSERT_EQUAL(SERVICE_PORT_OK, service_port_poll(1u));
    {
        static uint8_t out[1024];
        TEST_ASSERT_TRUE(drv_usb_cdc_test_take_tx(out, (uint32_t)sizeof(out)) > 0u);
    }
}

/* Lead systemic ruling ask-bvzqpk: bounded seqlock retry loop (SERVICE_SEQLOCK_MAX_RETRIES). */
static void test_seqlock_success_on_last_attempt(void)
{
    service_session_status_t st;

    setup_port();
    /* Reads 1..LIMIT-1 torn, read LIMIT succeeds. */
    service_port_test_tear_seq_times(SERVICE_SEQLOCK_MAX_RETRIES - 1u);
    TEST_ASSERT_EQUAL(SERVICE_PORT_OK, service_port_get_session_status(&st));
    TEST_ASSERT_EQUAL_UINT32(SERVICE_SEQLOCK_MAX_RETRIES, service_port_test_seq_attempts());
}

static void test_seqlock_never_stable_times_out(void)
{
    service_session_status_t st;

    setup_port();
    service_port_test_tear_seq(true);
    service_port_test_tear_seq_times(0u);
    TEST_ASSERT_EQUAL(SERVICE_PORT_ERR_IO, service_port_get_session_status(&st));
    TEST_ASSERT_EQUAL_UINT32(SERVICE_SEQLOCK_MAX_RETRIES, service_port_test_seq_attempts());
    service_port_test_tear_seq(false);
    setup_port();
}

/* Lead ask-p4trig: loop-bound tests (see docs/bounded_loops.md). */
static void test_loop_help_and_phy_dump_reach_last(void)
{
    setup_port();
    usb_send("help\n", 1u);
    TEST_ASSERT_TRUE(contains(usb_out(), "dfu: unsupp"));
    usb_send("phy dump\n", 2u);
    TEST_ASSERT_TRUE(contains(usb_out(), "reg 30 ="));
}

static void test_loop_unlock_token_len_from_sc_len(void)
{
    setup_port();
    /* 33 bytes: sc_len must report 33 so unlock rejects it (> SVC_TOKEN_MAX_LEN). */
    usb_send("unlock " TOKEN "x\n", 1u);
    TEST_ASSERT_EQUAL_STRING("err: unlock failed\r\n", usb_out());
    usb_send("unlock " TOKEN "\n", 2u);
    TEST_ASSERT_EQUAL_STRING("ok: unlocked for 5000 ms\r\n", usb_out());
}

static void test_loop_uart_lockout_expires(void)
{
    uint32_t i;

    setup_port();
    for (i = 0u; i < SERVICE_UNLOCK_FAIL_LIMIT; i++) {
        TEST_ASSERT_EQUAL(SERVICE_PORT_ERR_AUTH_FAIL,
                          service_port_unlock(SERVICE_CH_UART3, "bad", 3u, 10u + i));
    }
    TEST_ASSERT_EQUAL(SERVICE_PORT_ERR_LOCKED,
                      service_port_unlock(SERVICE_CH_UART3, TOKEN, (uint32_t)strlen(TOKEN), 20u));
    TEST_ASSERT_EQUAL(SERVICE_PORT_OK, service_port_poll(10u + SERVICE_UNLOCK_LOCKOUT_MS + 10u));
    TEST_ASSERT_EQUAL(SERVICE_PORT_OK,
                      service_port_unlock(SERVICE_CH_UART3, TOKEN, (uint32_t)strlen(TOKEN),
                                          10u + SERVICE_UNLOCK_LOCKOUT_MS + 11u));
}

static void test_loop_uart_read_honours_max_len(void)
{
    static const uint8_t in[5] = { 'a', 'b', 'c', 'd', 'e' };
    uint8_t out[8] = { 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u };
    uint32_t n = 99u;

    setup_port();
    drv_uart_test_inject_rx(in, 5u);
    TEST_ASSERT_EQUAL(DRV_UART_OK, drv_uart_read(out, 3u, &n));
    TEST_ASSERT_EQUAL_UINT32(3u, n);
    TEST_ASSERT_EQUAL_UINT8('c', out[2]);
    TEST_ASSERT_EQUAL_UINT8(0u, out[3]);
    TEST_ASSERT_EQUAL(DRV_UART_OK, drv_uart_read(out, 8u, &n));
    TEST_ASSERT_EQUAL_UINT32(2u, n);
}

static void test_loop_hash_checks_last_byte(void)
{
    uint8_t h[32];

    (void)memset(h, 0xFF, sizeof(h));
    TEST_ASSERT_TRUE(service_port_test_hash_erased(h));
    h[31] = 0xFEu;
    TEST_ASSERT_FALSE(service_port_test_hash_erased(h));
    h[31] = 0xFFu;
    h[0] = 0xFEu;
    TEST_ASSERT_FALSE(service_port_test_hash_erased(h));

    (void)memset(h, 0x00, sizeof(h));
    TEST_ASSERT_TRUE(service_port_test_hash_blank(h));
    h[31] = 0x01u;
    TEST_ASSERT_FALSE(service_port_test_hash_blank(h));
    h[31] = 0x00u;
    h[0] = 0x01u;
    TEST_ASSERT_FALSE(service_port_test_hash_blank(h));
}


/* src/service_port.c sp_zero, called directly through the host hook.
 * buf[32] is filled non-zero; byte 32 is a sentinel in the same array object,
 * so no struct padding or layout assumption is involved. */
static void test_loop_sp_zero_clears_last_byte_and_stops(void)
{
    char box[33];
    uint32_t i;

    for (i = 0u; i < 33u; i++) {
        box[i] = 'A';
    }
    service_port_test_zero(box, 32u);
    for (i = 0u; i < 32u; i++) {
        TEST_ASSERT_EQUAL_CHAR('\0', box[i]);
    }
    TEST_ASSERT_EQUAL_CHAR('A', box[32]);
}

/* src/service_port.c register_cmd name check: 32 non-NUL bytes in an exact
 * 32-byte object. The loop reads name[0..31]; name[32] is outside the object. */
static void test_loop_register_cmd_unterminated_exact_32(void)
{
    static char raw[32];
    service_cmd_desc_t d;

    setup_port();
    (void)memset(raw, 'b', sizeof(raw));
    d.name = raw;
    d.help = NULL;
    d.handler = null_help_handler;
    TEST_ASSERT_EQUAL(SERVICE_PORT_ERR_PARAM, service_port_register_cmd(&d));
}

/* src/service_cmds.c phy dump: a successful dump marks the line accepted and
 * refreshes the session timer. A mutant that reads register 32 gets
 * ETH_IF_ERR_PARAM, returns ERR_IO and leaves last_rx_ms stale. */
static void test_loop_phy_dump_refreshes_session(void)
{
    service_session_status_t st;

    setup_port();
    service_port_session_start(SERVICE_CH_USB_CDC);
    usb_send("phy dump\n", 1000u);
    TEST_ASSERT_EQUAL(SERVICE_PORT_OK, service_port_get_session_status(&st));
    TEST_ASSERT_EQUAL_UINT32(1000u, st.last_rx_ms);
}

static void test_loop_reinit_keeps_config_and_channel_state(void)
{
    bsp_flash_cfg_block_t cfg;

    setup_port();
    make_cfg(&cfg, TOKEN);
    TEST_ASSERT_TRUE(service_port_set_config(&cfg));
    /* Re-init must not touch s_cfg / s_cfg_valid (they follow the channel arrays). */
    TEST_ASSERT_EQUAL(SERVICE_PORT_OK, service_port_init(SERVICE_PORT_SESSION_TIMEOUT_MS));
    TEST_ASSERT_EQUAL(SERVICE_PORT_OK, service_cmds_register_all());
    TEST_ASSERT_EQUAL(SERVICE_PORT_OK,
                      service_port_unlock(SERVICE_CH_USB_CDC, TOKEN, (uint32_t)strlen(TOKEN), 5u));
}

void run_phase_b_tests(void)
{
    RUN_TEST(test_sha256_fips_kats);
    RUN_TEST(test_sha256_params_and_three_blocks);
    RUN_TEST(test_sha256_constant_time_compare);
    RUN_TEST(test_terminators_cr_lf_crlf_once);
    RUN_TEST(test_empty_lines_and_whitespace);
    RUN_TEST(test_line_too_long_and_bad_char);
    RUN_TEST(test_fuzz_malformed_lines_never_crash);
    RUN_TEST(test_unlock_success_and_window);
    RUN_TEST(test_unlock_wrong_token_and_no_echo);
    RUN_TEST(test_unlock_log_has_no_token);
    RUN_TEST(test_unlock_rate_limit);
    RUN_TEST(test_unlock_success_resets_failure_run);
    RUN_TEST(test_unlock_invalid_config_fail_closed);
    RUN_TEST(test_lv_on_requires_unlock_same_channel);
    RUN_TEST(test_new_channel_unlock_invalidates_other);
    RUN_TEST(test_disconnect_and_timeout_clear_unlock);
    RUN_TEST(test_session_refresh_accepted_only);
    RUN_TEST(test_session_ends_when_lv_off);
    RUN_TEST(test_help_info_status_gpio);
    RUN_TEST(test_inv_commands);
    RUN_TEST(test_can_commands);
    RUN_TEST(test_vbat_cal);
    RUN_TEST(test_phy_log_reboot_dfu_fault_lv);
    RUN_TEST(test_reboot_hook_called);
    RUN_TEST(test_uart_channel_replies_and_lv_states);
    RUN_TEST(test_internal_null_and_bounds);
    RUN_TEST(test_tx_full_drops_reply);
    RUN_TEST(test_mpu_region_params);
    RUN_TEST(test_qm_checkin_each_cycle);
    RUN_TEST(test_coverage_edges);
    RUN_TEST(test_review_register_cmd_names);
    RUN_TEST(test_review_status_pre_init_and_seqlock);
    RUN_TEST(test_review_auth_fail_count_saturates);
    RUN_TEST(test_review_zero_hash_fail_closed);
    RUN_TEST(test_review_lockout_survives_reconnect_and_switch);
    RUN_TEST(test_review_parser_numeric_rules);
    RUN_TEST(test_review_split_crlf_and_overlong);
    RUN_TEST(test_review_eeprom_set_generic_reply);
    RUN_TEST(test_review_rx_overrun_saturates_and_rings_wrap);
    RUN_TEST(test_review_name_equal_bound);
    RUN_TEST(test_review_mpu_attributes);
    RUN_TEST(test_service_init_single_entry);
    RUN_TEST(test_seqlock_success_on_last_attempt);
    RUN_TEST(test_seqlock_never_stable_times_out);
    RUN_TEST(test_loop_help_and_phy_dump_reach_last);
    RUN_TEST(test_loop_unlock_token_len_from_sc_len);
    RUN_TEST(test_loop_uart_lockout_expires);
    RUN_TEST(test_loop_uart_read_honours_max_len);
    RUN_TEST(test_loop_hash_checks_last_byte);
    RUN_TEST(test_loop_reinit_keeps_config_and_channel_state);
    RUN_TEST(test_loop_sp_zero_clears_last_byte_and_stops);
    RUN_TEST(test_loop_register_cmd_unterminated_exact_32);
    RUN_TEST(test_loop_phy_dump_refreshes_session);
}
