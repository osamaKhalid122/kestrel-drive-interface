void run_phase_b_tests(void);

/**
 * @file test_service_phase_a.c
 * @brief WP6 Phase A skeleton tests (contract API, command table, driver stubs).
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
#include "service_cmds.h"
#include "service_port_if.h"
#include "service_task.h"

void setUp(void)
{
    osal_stub_reset();
    supervision_stub_reset();
}

void tearDown(void)
{
}

static service_port_status_t dummy_handler(service_channel_t ch,
                                           uint32_t argc,
                                           const char * const *argv,
                                           service_write_fn_t write)
{
    (void)ch;
    (void)argc;
    (void)argv;
    (void)write;
    return SERVICE_PORT_OK;
}

static void test_init_default_and_custom_timeout(void)
{
    service_session_status_t st;

    TEST_ASSERT_EQUAL(SERVICE_PORT_OK, service_port_init(SERVICE_PORT_SESSION_TIMEOUT_MS));
    TEST_ASSERT_EQUAL(SERVICE_PORT_OK, service_port_get_session_status(&st));
    TEST_ASSERT_EQUAL_UINT32(SERVICE_PORT_SESSION_TIMEOUT_MS, st.session_timeout_ms);
    TEST_ASSERT_EQUAL_UINT32(30000u, st.session_timeout_ms);
    TEST_ASSERT_FALSE(st.unlocked);
    TEST_ASSERT_FALSE(st.session_timed_out);

    TEST_ASSERT_EQUAL(SERVICE_PORT_OK, service_port_init(1234u));
    TEST_ASSERT_EQUAL(SERVICE_PORT_OK, service_port_get_session_status(&st));
    TEST_ASSERT_EQUAL_UINT32(1234u, st.session_timeout_ms);
}

static void test_init_zero_timeout_rejected(void)
{
    service_session_status_t st;

    /* Contracts v1.1: session_timeout_ms == 0 is invalid and must not change state. */
    TEST_ASSERT_EQUAL(SERVICE_PORT_OK, service_port_init(4321u));
    TEST_ASSERT_EQUAL(SERVICE_PORT_ERR_PARAM, service_port_init(0u));
    TEST_ASSERT_EQUAL(SERVICE_PORT_OK, service_port_get_session_status(&st));
    TEST_ASSERT_EQUAL_UINT32(4321u, st.session_timeout_ms);
}

static void test_status_null_rejected(void)
{
    TEST_ASSERT_EQUAL(SERVICE_PORT_ERR_PARAM, service_port_get_session_status(NULL));
}

static void test_register_validation(void)
{
    static const service_cmd_desc_t ok = { "alpha", "a", dummy_handler };
    static const service_cmd_desc_t noname = { NULL, "a", dummy_handler };
    static const service_cmd_desc_t nohandler = { "beta", "b", NULL };
    static const service_cmd_desc_t empty = { "", "e", dummy_handler };

    TEST_ASSERT_EQUAL(SERVICE_PORT_OK, service_port_init(SERVICE_PORT_SESSION_TIMEOUT_MS));
    TEST_ASSERT_EQUAL(SERVICE_PORT_ERR_PARAM, service_port_register_cmd(NULL));
    TEST_ASSERT_EQUAL(SERVICE_PORT_ERR_PARAM, service_port_register_cmd(&noname));
    TEST_ASSERT_EQUAL(SERVICE_PORT_ERR_PARAM, service_port_register_cmd(&nohandler));
    TEST_ASSERT_EQUAL(SERVICE_PORT_ERR_PARAM, service_port_register_cmd(&empty));
    TEST_ASSERT_EQUAL(SERVICE_PORT_OK, service_port_register_cmd(&ok));
    TEST_ASSERT_EQUAL(SERVICE_PORT_ERR_DUPLICATE, service_port_register_cmd(&ok));
}

static void test_register_table_full(void)
{
    static const char * const names[SERVICE_PORT_MAX_CMDS + 1u] = {
        "c00", "c01", "c02", "c03", "c04", "c05", "c06", "c07",
        "c08", "c09", "c10", "c11", "c12", "c13", "c14", "c15",
        "c16", "c17", "c18", "c19", "c20", "c21", "c22", "c23", "c24"
    };
    static service_cmd_desc_t d[SERVICE_PORT_MAX_CMDS + 1u];
    uint32_t i;

    TEST_ASSERT_EQUAL(SERVICE_PORT_OK, service_port_init(SERVICE_PORT_SESSION_TIMEOUT_MS));
    for (i = 0u; i <= SERVICE_PORT_MAX_CMDS; i++) {
        d[i].name = names[i];
        d[i].help = "";
        d[i].handler = dummy_handler;
    }
    for (i = 0u; i < SERVICE_PORT_MAX_CMDS; i++) {
        TEST_ASSERT_EQUAL(SERVICE_PORT_OK, service_port_register_cmd(&d[i]));
    }
    TEST_ASSERT_EQUAL(SERVICE_PORT_ERR_TABLE_FULL, service_port_register_cmd(&d[SERVICE_PORT_MAX_CMDS]));
}

static void test_register_unterminated_names_fail_closed(void)
{
    /* Names without NUL inside the bound: comparison must fail closed (not equal). */
    static char long_a[SERVICE_PORT_MAX_LINE_BYTES + 1u];
    static char long_b[SERVICE_PORT_MAX_LINE_BYTES + 1u];
    static service_cmd_desc_t da = { long_a, "", dummy_handler };
    static service_cmd_desc_t db = { long_b, "", dummy_handler };

    (void)memset(long_a, 'x', sizeof(long_a));
    (void)memset(long_b, 'x', sizeof(long_b));

    TEST_ASSERT_EQUAL(SERVICE_PORT_OK, service_port_init(SERVICE_PORT_SESSION_TIMEOUT_MS));
    /* WP6-05: names without a NUL within 31 printable characters are rejected. */
    TEST_ASSERT_EQUAL(SERVICE_PORT_ERR_PARAM, service_port_register_cmd(&da));
    TEST_ASSERT_EQUAL(SERVICE_PORT_ERR_PARAM, service_port_register_cmd(&db));
}

static void test_builtin_commands_register(void)
{
    TEST_ASSERT_EQUAL(SERVICE_PORT_OK, service_port_init(SERVICE_PORT_SESSION_TIMEOUT_MS));
    TEST_ASSERT_EQUAL(SERVICE_PORT_OK, service_cmds_register_all());
    /* Second registration is rejected as duplicate, and stops at the first error. */
    TEST_ASSERT_EQUAL(SERVICE_PORT_ERR_DUPLICATE, service_cmds_register_all());
}

static void test_poll_skeleton(void)
{
    TEST_ASSERT_EQUAL(SERVICE_PORT_OK, service_port_init(SERVICE_PORT_SESSION_TIMEOUT_MS));
    TEST_ASSERT_EQUAL(SERVICE_PORT_OK, service_port_poll(10u));
}

static void test_unlock_skeleton_fail_closed(void)
{
    service_session_status_t st;

    TEST_ASSERT_EQUAL(SERVICE_PORT_OK, service_port_init(SERVICE_PORT_SESSION_TIMEOUT_MS));
    TEST_ASSERT_EQUAL(SERVICE_PORT_ERR_PARAM, service_port_unlock(SERVICE_CH_USB_CDC, NULL, 3u, 0u));
    TEST_ASSERT_EQUAL(SERVICE_PORT_ERR_PARAM, service_port_unlock(SERVICE_CH_USB_CDC, "abc", 0u, 0u));
    TEST_ASSERT_EQUAL(SERVICE_PORT_ERR_PARAM, service_port_unlock((service_channel_t)7, "abc", 3u, 0u));
    /* v1.1 KC-09 token bound: 32 accepted for checking, 33 rejected as PARAM. */
    TEST_ASSERT_EQUAL_UINT32(32u, SVC_TOKEN_MAX_LEN);
    TEST_ASSERT_EQUAL(SERVICE_PORT_ERR_PARAM,
                      service_port_unlock(SERVICE_CH_USB_CDC, "0123456789abcdef0123456789abcdef0",
                                          SVC_TOKEN_MAX_LEN + 1u, 0u));
    TEST_ASSERT_EQUAL(SERVICE_PORT_ERR_AUTH_FAIL,
                      service_port_unlock(SERVICE_CH_USB_CDC, "0123456789abcdef0123456789abcdef",
                                          SVC_TOKEN_MAX_LEN, 0u));
    TEST_ASSERT_EQUAL(SERVICE_PORT_ERR_AUTH_FAIL, service_port_unlock(SERVICE_CH_USB_CDC, "abc", 3u, 0u));
    TEST_ASSERT_EQUAL(SERVICE_PORT_ERR_AUTH_FAIL, service_port_unlock(SERVICE_CH_UART3, "abc", 3u, 0u));
    TEST_ASSERT_EQUAL(SERVICE_PORT_OK, service_port_get_session_status(&st));
    TEST_ASSERT_FALSE(st.unlocked);
    TEST_ASSERT_EQUAL_UINT32(3u, st.auth_fail_count);
}

static void test_usb_cdc_stub(void)
{
    uint8_t buf[4];
    uint32_t n = 99u;

    TEST_ASSERT_EQUAL(DRV_USB_CDC_ERR_NOT_INIT, drv_usb_cdc_read(buf, 4u, &n));
    TEST_ASSERT_EQUAL(DRV_USB_CDC_ERR_NOT_INIT, drv_usb_cdc_write(buf, 4u, &n));
    TEST_ASSERT_EQUAL(DRV_USB_CDC_OK, drv_usb_cdc_init());
    TEST_ASSERT_EQUAL(DRV_USB_CDC_ERR_PARAM, drv_usb_cdc_read(buf, 4u, NULL));
    TEST_ASSERT_EQUAL(DRV_USB_CDC_ERR_PARAM, drv_usb_cdc_read(NULL, 4u, &n));
    TEST_ASSERT_EQUAL(DRV_USB_CDC_ERR_PARAM, drv_usb_cdc_write(buf, 4u, NULL));
    TEST_ASSERT_EQUAL(DRV_USB_CDC_ERR_PARAM, drv_usb_cdc_write(NULL, 4u, &n));
    TEST_ASSERT_EQUAL(DRV_USB_CDC_OK, drv_usb_cdc_read(NULL, 0u, &n));
    TEST_ASSERT_EQUAL_UINT32(0u, n);
    TEST_ASSERT_EQUAL(DRV_USB_CDC_OK, drv_usb_cdc_read(buf, 4u, &n));
    TEST_ASSERT_EQUAL_UINT32(0u, n);
    TEST_ASSERT_EQUAL(DRV_USB_CDC_OK, drv_usb_cdc_write(NULL, 0u, &n));
    TEST_ASSERT_EQUAL(DRV_USB_CDC_OK, drv_usb_cdc_write(buf, 4u, &n));
    TEST_ASSERT_EQUAL_UINT32(4u, n);
    TEST_ASSERT_FALSE(drv_usb_cdc_is_connected());
    drv_usb_cdc_test_set_connected(true);
    TEST_ASSERT_TRUE(drv_usb_cdc_is_connected());
}

static void test_usb_cdc_stub_rx_inject(void)
{
    static const uint8_t in[3] = { 'a', 'b', '\n' };
    uint8_t buf[4] = { 0u, 0u, 0u, 0u };
    uint32_t n = 0u;

    TEST_ASSERT_EQUAL(DRV_USB_CDC_OK, drv_usb_cdc_init());
    drv_usb_cdc_test_inject_rx(in, 3u);
    drv_usb_cdc_test_inject_rx(NULL, 3u);
    TEST_ASSERT_EQUAL(DRV_USB_CDC_OK, drv_usb_cdc_read(buf, 2u, &n));
    TEST_ASSERT_EQUAL_UINT32(2u, n);
    TEST_ASSERT_EQUAL_UINT8('a', buf[0]);
    TEST_ASSERT_EQUAL(DRV_USB_CDC_OK, drv_usb_cdc_read(buf, 4u, &n));
    TEST_ASSERT_EQUAL_UINT32(1u, n);
    TEST_ASSERT_EQUAL_UINT8('\n', buf[0]);
}

static void test_uart_stub_rx_inject(void)
{
    static uint8_t in[DRV_UART_RING_BYTES + 4u];
    uint8_t buf[4] = { 0u, 0u, 0u, 0u };
    uint32_t n = 0u;

    (void)memset(in, 'z', sizeof(in));
    TEST_ASSERT_EQUAL(DRV_UART_OK, drv_uart_init());
    drv_uart_test_inject_rx(in, 3u);
    drv_uart_test_inject_rx(NULL, 3u);
    TEST_ASSERT_EQUAL(DRV_UART_OK, drv_uart_read(buf, 4u, &n));
    TEST_ASSERT_EQUAL_UINT32(3u, n);
    TEST_ASSERT_EQUAL_UINT8('z', buf[0]);
    drv_uart_test_inject_rx(in, (uint32_t)sizeof(in));
    TEST_ASSERT_TRUE(drv_uart_rx_overrun_count() > 0u);
}

static void test_usb_cdc_stub_tx_full(void)
{
    static uint8_t big[DRV_USB_CDC_RING_BYTES + 8u];
    uint32_t n = 0u;

    TEST_ASSERT_EQUAL(DRV_USB_CDC_OK, drv_usb_cdc_init());
    TEST_ASSERT_EQUAL(DRV_USB_CDC_OK, drv_usb_cdc_write(big, (uint32_t)sizeof(big), &n));
    TEST_ASSERT_EQUAL_UINT32(DRV_USB_CDC_RING_BYTES - 1u, n); /* circular ring keeps one slot empty */
    TEST_ASSERT_EQUAL(DRV_USB_CDC_OK, drv_usb_cdc_write(big, 1u, &n));
    TEST_ASSERT_EQUAL_UINT32(0u, n);
}

static void test_uart_stub(void)
{
    uint8_t buf[4];
    uint32_t n = 99u;

    TEST_ASSERT_EQUAL(DRV_UART_ERR_NOT_INIT, drv_uart_read(buf, 4u, &n));
    TEST_ASSERT_EQUAL(DRV_UART_ERR_NOT_INIT, drv_uart_write(buf, 4u, &n));
    TEST_ASSERT_EQUAL(DRV_UART_OK, drv_uart_init());
    TEST_ASSERT_EQUAL(DRV_UART_ERR_PARAM, drv_uart_read(buf, 4u, NULL));
    TEST_ASSERT_EQUAL(DRV_UART_ERR_PARAM, drv_uart_read(NULL, 4u, &n));
    TEST_ASSERT_EQUAL(DRV_UART_ERR_PARAM, drv_uart_write(buf, 4u, NULL));
    TEST_ASSERT_EQUAL(DRV_UART_ERR_PARAM, drv_uart_write(NULL, 4u, &n));
    TEST_ASSERT_EQUAL(DRV_UART_OK, drv_uart_read(NULL, 0u, &n));
    TEST_ASSERT_EQUAL_UINT32(0u, n);
    TEST_ASSERT_EQUAL(DRV_UART_OK, drv_uart_read(buf, 4u, &n));
    TEST_ASSERT_EQUAL_UINT32(0u, n);
    TEST_ASSERT_EQUAL(DRV_UART_OK, drv_uart_write(NULL, 0u, &n));
    TEST_ASSERT_EQUAL(DRV_UART_OK, drv_uart_write(buf, 4u, &n));
    TEST_ASSERT_EQUAL_UINT32(4u, n);
    TEST_ASSERT_EQUAL_UINT32(0u, drv_uart_rx_overrun_count());
}

static void test_uart_stub_tx_full(void)
{
    static uint8_t big[DRV_UART_RING_BYTES + 8u];
    uint32_t n = 0u;

    TEST_ASSERT_EQUAL(DRV_UART_OK, drv_uart_init());
    TEST_ASSERT_EQUAL(DRV_UART_OK, drv_uart_write(big, (uint32_t)sizeof(big), &n));
    TEST_ASSERT_EQUAL_UINT32(DRV_UART_RING_BYTES - 1u, n); /* circular ring keeps one slot empty */
    TEST_ASSERT_EQUAL(DRV_UART_OK, drv_uart_write(big, 1u, &n));
    TEST_ASSERT_EQUAL_UINT32(0u, n);
}

static void test_service_task_start(void)
{
    TEST_ASSERT_EQUAL(OSAL_OK, service_task_start());
    TEST_ASSERT_EQUAL_UINT32(2u, SERVICE_TASK_PRIORITY);
    TEST_ASSERT_EQUAL_UINT32(768u, SERVICE_TASK_STACK_WORDS);
}

static void test_service_task_entry_host_bounded(void)
{
    TEST_ASSERT_EQUAL(SERVICE_PORT_OK, service_port_init(SERVICE_PORT_SESSION_TIMEOUT_MS));
    service_task_entry(NULL);
    /* Check-in held until contracts v1.1 supervision_checkin_qm() lands. */
    TEST_ASSERT_EQUAL_UINT32(1u, supervision_stub_qm_checkin_count(SUPERVISION_QM_TASK_SERVICE));
    TEST_ASSERT_EQUAL_UINT32(1u, service_task_test_cycle_count());
}

static void test_before_init_rejected(void)
{
    static const service_cmd_desc_t ok = { "delta", "", dummy_handler };

    TEST_ASSERT_EQUAL(SERVICE_PORT_ERR_PARAM, service_port_register_cmd(&ok));
    TEST_ASSERT_EQUAL(SERVICE_PORT_ERR_PARAM, service_port_poll(0u));
    TEST_ASSERT_EQUAL(SERVICE_PORT_ERR_PARAM, service_port_unlock(SERVICE_CH_USB_CDC, "abc", 3u, 0u));
    TEST_ASSERT_FALSE(drv_usb_cdc_is_connected());
}

static void test_usb_cdc_inject_when_full(void)
{
    static uint8_t in[DRV_USB_CDC_RING_BYTES + 4u];
    uint8_t buf[4];
    uint32_t n = 0u;

    TEST_ASSERT_EQUAL(DRV_USB_CDC_OK, drv_usb_cdc_init());
    drv_usb_cdc_test_inject_rx(in, (uint32_t)sizeof(in));
    TEST_ASSERT_EQUAL(DRV_USB_CDC_OK, drv_usb_cdc_read(buf, 4u, &n));
    TEST_ASSERT_EQUAL_UINT32(4u, n);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_before_init_rejected);
    RUN_TEST(test_init_default_and_custom_timeout);
    RUN_TEST(test_init_zero_timeout_rejected);
    RUN_TEST(test_status_null_rejected);
    RUN_TEST(test_register_validation);
    RUN_TEST(test_register_table_full);
    RUN_TEST(test_register_unterminated_names_fail_closed);
    RUN_TEST(test_builtin_commands_register);
    RUN_TEST(test_poll_skeleton);
    RUN_TEST(test_unlock_skeleton_fail_closed);
    RUN_TEST(test_usb_cdc_stub);
    RUN_TEST(test_usb_cdc_stub_rx_inject);
    RUN_TEST(test_usb_cdc_inject_when_full);
    RUN_TEST(test_usb_cdc_stub_tx_full);
    RUN_TEST(test_uart_stub);
    RUN_TEST(test_uart_stub_rx_inject);
    RUN_TEST(test_uart_stub_tx_full);
    RUN_TEST(test_service_task_start);
    RUN_TEST(test_service_task_entry_host_bounded);
    run_phase_b_tests();
    return UNITY_END();
}
