/*
 * KDI-1 WP4 CAN: Unity tests.
 */
#if defined(CAN_INV_HOST_TEST) && defined(BUILD_PROFILE_RELEASE)
#error "CAN_INV_HOST_TEST hooks must not be compiled in a RELEASE build"
#endif
#include "unity.h"

#include <string.h>

#include "bsp_pd2.h"
#include "can_inv_bit_timing.h"
#include "can_inv_bus_silent.h"
#include "can_inv_codec.h"
#include "can_inv_core.h"
#include "drv_fdcan.h"
#include "inverter_if.h"
#include "wp4_host_stubs.h"
#include "fdcan_hw_host.h"

static bool s_bound = false;

void setUp(void)
{
    wp4_stub_reset();
    if (!s_bound) {
        supervision_handle_t h;
        h.slot_token = WP4_STUB_CAN_INV_TOKEN;
        (void)can_inv_bind_supervision_handle(&h);
        s_bound = true;
    }
}


void tearDown(void)
{
}

static bsp_flash_cfg_block_t make_cfg(uint32_t bitrate, uint8_t fd)
{
    bsp_flash_cfg_block_t c;

    (void)memset(&c, 0, sizeof(c));
    c.magic = BSP_FLASH_CFG_MAGIC;
    c.version = BSP_FLASH_CFG_VERSION;
    c.can_bitrate_bps = bitrate;
    c.can_fd_enable = fd;
    return c;
}

static can_inv_frame_t make_state_frame(uint8_t state, uint8_t f_lo, uint8_t f_hi,
                                        uint8_t m_lo, uint8_t m_hi)
{
    can_inv_frame_t f;

    (void)memset(&f, 0, sizeof(f));
    f.id = CAN_INV_ID_STATE_RX;
    f.dlc = 8u;
    f.data[0] = state;
    f.data[1] = f_lo;
    f.data[2] = f_hi;
    f.data[6] = m_lo;
    f.data[7] = m_hi;
    return f;
}

/* ---------------- bit timing ---------------- */

static void test_timing_table_values(void)
{
    static const uint32_t rates[4] = { 125000u, 250000u, 500000u, 1000000u };
    static const uint16_t nbrp[4] = { 39u, 19u, 9u, 4u };
    static const uint32_t nbtp[4] = { 0x00270C01u, 0x00130C01u, 0x00090C01u, 0x00040C01u };
    uint32_t i;

    TEST_ASSERT_EQUAL_UINT32(4u, can_inv_bit_timing_count());
    for (i = 0u; i < 4u; i++) {
        can_inv_bit_timing_t t;
        can_inv_bit_timing_t e;

        TEST_ASSERT_TRUE(can_inv_bit_timing_lookup(rates[i], &t));
        TEST_ASSERT_EQUAL_UINT16(nbrp[i], t.nbrp);
        TEST_ASSERT_EQUAL_UINT8(12u, t.ntseg1);
        TEST_ASSERT_EQUAL_UINT8(1u, t.ntseg2);
        TEST_ASSERT_EQUAL_UINT8(0u, t.nsjw);
        TEST_ASSERT_EQUAL_HEX32(nbtp[i], t.nbtp);
        /* Host test computes bitrate and sample point from the programmed fields. */
        TEST_ASSERT_EQUAL_UINT32(rates[i],
            can_inv_bit_timing_bitrate_hz(CAN_INV_KERNEL_CLOCK_HZ, t.nbrp, t.ntseg1, t.ntseg2));
        TEST_ASSERT_EQUAL_UINT32(875u,
            can_inv_bit_timing_sample_point_permille(t.ntseg1, t.ntseg2));
        TEST_ASSERT_TRUE(can_inv_bit_timing_entry(i, &e));
        TEST_ASSERT_EQUAL_UINT32(rates[i], e.bitrate_bps);
    }
}

static void test_timing_rejects(void)
{
    can_inv_bit_timing_t t;

    t.nbrp = 0x55u;
    TEST_ASSERT_FALSE(can_inv_bit_timing_lookup(800000u, &t));
    TEST_ASSERT_EQUAL_UINT16(0x55u, t.nbrp);
    TEST_ASSERT_FALSE(can_inv_bit_timing_lookup(500000u, NULL));
    TEST_ASSERT_FALSE(can_inv_bit_timing_entry(4u, &t));
    TEST_ASSERT_FALSE(can_inv_bit_timing_entry(0u, NULL));
    /* Non-exact division and degenerate fields return 0. */
    TEST_ASSERT_EQUAL_UINT32(0u, can_inv_bit_timing_bitrate_hz(80000000u, 8u, 12u, 1u));
    /* Degenerate case: NTSEG1 = NTSEG2 = 0 gives 2 tq per bit, SP = 2/3. */
    TEST_ASSERT_EQUAL_UINT32(666u, can_inv_bit_timing_sample_point_permille(0u, 0u));
}

/* ---------------- codec ---------------- */

static void test_codec_state_mapping_all(void)
{
    static const uint8_t raw[6] = { 0u, 1u, 2u, 3u, 5u, 6u };
    static const can_inv_state_t exp[6] = {
        CAN_INV_STATE_INIT, CAN_INV_STATE_READY_TO_SWITCH, CAN_INV_STATE_ACTIVELY_SWITCHING,
        CAN_INV_STATE_FAULTED, CAN_INV_STATE_DISABLING, CAN_INV_STATE_FAULTING
    };
    uint32_t i;

    for (i = 0u; i < 6u; i++) {
        TEST_ASSERT_EQUAL_INT(exp[i], can_inv_codec_map_state(raw[i]));
    }
    TEST_ASSERT_EQUAL_INT(CAN_INV_STATE_UNKNOWN, can_inv_codec_map_state(4u));
    TEST_ASSERT_EQUAL_INT(CAN_INV_STATE_UNKNOWN, can_inv_codec_map_state(7u));
    TEST_ASSERT_EQUAL_INT(CAN_INV_STATE_UNKNOWN, can_inv_codec_map_state(17u));
    TEST_ASSERT_EQUAL_INT(CAN_INV_STATE_UNKNOWN, can_inv_codec_map_state(0xFFu));
}

static void test_codec_decode_016_endianness(void)
{
    can_inv_frame_t f = make_state_frame(3u, 0x34u, 0x12u, 0xFFu, 0xFFu);
    can_inv_state_msg_t m;

    TEST_ASSERT_EQUAL_INT(CAN_INV_RX_STATE, can_inv_codec_decode_rx(&f, &m));
    TEST_ASSERT_EQUAL_INT(CAN_INV_STATE_FAULTED, m.state);
    TEST_ASSERT_EQUAL_HEX16(0x1234u, m.fault_bits);
    TEST_ASSERT_EQUAL_HEX16(0xFFFFu, m.millis_since_last_cmd);
    TEST_ASSERT_EQUAL_INT(CAN_INV_RX_STATE, can_inv_codec_decode_rx(&f, NULL));

    f = make_state_frame(2u, 0x00u, 0x80u, 0x01u, 0x00u);
    TEST_ASSERT_EQUAL_INT(CAN_INV_RX_STATE, can_inv_codec_decode_rx(&f, &m));
    TEST_ASSERT_EQUAL_HEX16(0x8000u, m.fault_bits);
    TEST_ASSERT_EQUAL_UINT16(1u, m.millis_since_last_cmd);
}

static void test_codec_decode_classification(void)
{
    can_inv_frame_t f = make_state_frame(1u, 0u, 0u, 0u, 0u);

    TEST_ASSERT_EQUAL_INT(CAN_INV_RX_MALFORMED, can_inv_codec_decode_rx(NULL, NULL));
    f.dlc = 7u;
    TEST_ASSERT_EQUAL_INT(CAN_INV_RX_MALFORMED, can_inv_codec_decode_rx(&f, NULL));
    f.dlc = 9u;
    TEST_ASSERT_EQUAL_INT(CAN_INV_RX_MALFORMED, can_inv_codec_decode_rx(&f, NULL));
    f.dlc = 8u;
    f.extended = true;
    TEST_ASSERT_EQUAL_INT(CAN_INV_RX_IGNORED, can_inv_codec_decode_rx(&f, NULL));
    f.extended = false;
    f.remote = true;
    TEST_ASSERT_EQUAL_INT(CAN_INV_RX_IGNORED, can_inv_codec_decode_rx(&f, NULL));
    f.remote = false;
    f.fd = true;
    TEST_ASSERT_EQUAL_INT(CAN_INV_RX_IGNORED, can_inv_codec_decode_rx(&f, NULL));
    f.fd = false;
    f.id = 0x800u;
    TEST_ASSERT_EQUAL_INT(CAN_INV_RX_IGNORED, can_inv_codec_decode_rx(&f, NULL));
    f.id = CAN_INV_ID_EEPROM_SET_RSP_LOCAL;
    TEST_ASSERT_EQUAL_INT(CAN_INV_RX_EEPROM_SET_RSP, can_inv_codec_decode_rx(&f, NULL));
    f.id = CAN_INV_ID_EEPROM_GET_RSP_RX;
    TEST_ASSERT_EQUAL_INT(CAN_INV_RX_EEPROM_GET_RSP, can_inv_codec_decode_rx(&f, NULL));
    f.id = 0x020u;
    TEST_ASSERT_EQUAL_INT(CAN_INV_RX_IGNORED, can_inv_codec_decode_rx(&f, NULL));
}

static void test_codec_encode_disable_and_clear(void)
{
    can_inv_frame_t f;
    static const can_inv_state_t others[6] = {
        CAN_INV_STATE_INIT, CAN_INV_STATE_READY_TO_SWITCH, CAN_INV_STATE_ACTIVELY_SWITCHING,
        CAN_INV_STATE_DISABLING, CAN_INV_STATE_FAULTING, CAN_INV_STATE_UNKNOWN
    };
    uint32_t i;

    TEST_ASSERT_FALSE(can_inv_codec_encode_disable(NULL));
    TEST_ASSERT_TRUE(can_inv_codec_encode_disable(&f));
    TEST_ASSERT_EQUAL_HEX32(0x019u, f.id);
    TEST_ASSERT_EQUAL_UINT8(5u, f.dlc);
    TEST_ASSERT_EQUAL_UINT8(0x00u, f.data[0]);
    for (i = 1u; i < 8u; i++) {
        TEST_ASSERT_EQUAL_UINT8(0u, f.data[i]);
    }
    TEST_ASSERT_TRUE(can_inv_codec_tx_allowed(&f));

    TEST_ASSERT_TRUE(can_inv_codec_encode_clear_faults(CAN_INV_STATE_FAULTED, &f));
    TEST_ASSERT_EQUAL_HEX32(0x019u, f.id);
    TEST_ASSERT_EQUAL_UINT8(5u, f.dlc);
    TEST_ASSERT_EQUAL_UINT8(0xFFu, f.data[0]);
    TEST_ASSERT_TRUE(can_inv_codec_tx_allowed(&f));

    for (i = 0u; i < 6u; i++) {
        TEST_ASSERT_FALSE(can_inv_codec_encode_clear_faults(others[i], &f));
    }
    TEST_ASSERT_FALSE(can_inv_codec_encode_clear_faults(CAN_INV_STATE_FAULTED, NULL));
}

static void test_codec_tx_guard_rejects_motion_and_eeprom_set(void)
{
    can_inv_frame_t f;
    static const uint8_t motion[3] = { CAN_INV_CMD_TORQUE, CAN_INV_CMD_VEL_EDEG_S, CAN_INV_CMD_VEL_MRPM };
    uint32_t i;

    TEST_ASSERT_FALSE(can_inv_codec_tx_allowed(NULL));
    for (i = 0u; i < 3u; i++) {
        (void)can_inv_codec_encode_disable(&f);
        f.data[0] = motion[i];
        TEST_ASSERT_FALSE(can_inv_codec_tx_allowed(&f));
    }
    (void)can_inv_codec_encode_disable(&f);
    f.data[2] = 1u; /* non-zero DATA */
    TEST_ASSERT_FALSE(can_inv_codec_tx_allowed(&f));
    (void)can_inv_codec_encode_disable(&f);
    f.dlc = 8u;
    TEST_ASSERT_FALSE(can_inv_codec_tx_allowed(&f));
    (void)can_inv_codec_encode_disable(&f);
    f.extended = true;
    TEST_ASSERT_FALSE(can_inv_codec_tx_allowed(&f));
    (void)can_inv_codec_encode_disable(&f);
    f.extended = false;
    f.remote = true;
    TEST_ASSERT_FALSE(can_inv_codec_tx_allowed(&f));
    (void)can_inv_codec_encode_disable(&f);
    f.remote = false;
    f.fd = true;
    TEST_ASSERT_FALSE(can_inv_codec_tx_allowed(&f));

    (void)memset(&f, 0, sizeof(f));
    f.id = CAN_INV_ID_EEPROM_SET_LOCAL;
    f.dlc = 8u;
    TEST_ASSERT_FALSE(can_inv_codec_tx_allowed(&f));
    f.id = 0x202u;
    TEST_ASSERT_FALSE(can_inv_codec_tx_allowed(&f));

    TEST_ASSERT_FALSE(can_inv_codec_encode_eeprom_get(5u, CAN_INV_STATE_FAULTED, &f));
    TEST_ASSERT_FALSE(can_inv_codec_encode_eeprom_get(5u, CAN_INV_STATE_READY_TO_SWITCH, NULL));
    TEST_ASSERT_TRUE(can_inv_codec_encode_eeprom_get(5u, CAN_INV_STATE_READY_TO_SWITCH, &f));
    TEST_ASSERT_EQUAL_HEX32(0x01Bu, f.id);
    TEST_ASSERT_EQUAL_UINT8(8u, f.dlc);
    TEST_ASSERT_EQUAL_UINT8(5u, f.data[0]);
    TEST_ASSERT_TRUE(can_inv_codec_tx_allowed(&f));
    f.dlc = 7u;
    TEST_ASSERT_FALSE(can_inv_codec_tx_allowed(&f));
}

/* ---------------- bus-silent policy ---------------- */

static void test_bus_silent_truth_table(void)
{
    can_inv_bus_inputs_t in;
    can_inv_bus_outputs_t out;
    uint32_t c;
    uint32_t l;
    uint32_t b;

    for (c = 0u; c < 2u; c++) {
        for (l = 0u; l < 2u; l++) {
            for (b = 0u; b < 2u; b++) {
                in.configured = (c != 0u);
                in.lv_active = (l != 0u);
                in.bus_off = (b != 0u);
                can_inv_bus_silent_eval(&in, &out);
                TEST_ASSERT_EQUAL(c == 0u, out.monitoring_mode);
                TEST_ASSERT_EQUAL(l != 0u, out.transceiver_normal);
                TEST_ASSERT_EQUAL((c != 0u) && (l != 0u) && (b == 0u), out.tx_allowed);
            }
        }
    }
    out.monitoring_mode = true;
    can_inv_bus_silent_eval(NULL, &out);
    can_inv_bus_silent_eval(&in, NULL);
    TEST_ASSERT_TRUE(out.monitoring_mode);
}

/* ---------------- core / contract API ---------------- */

static void test_init_unconfigured_is_bus_silent(void)
{
    bsp_flash_cfg_block_t cfg = make_cfg(500000u, 0u);
    can_inv_snapshot_t s;

    TEST_ASSERT_EQUAL_INT(CAN_INV_ERR_NOT_CONFIGURED, can_inv_init(NULL, true));
    TEST_ASSERT_TRUE(drv_fdcan_monitoring_mode());
    TEST_ASSERT_TRUE(bsp_pd2_is_standby());

    TEST_ASSERT_EQUAL_INT(CAN_INV_ERR_NOT_CONFIGURED, can_inv_init(&cfg, false));
    cfg.magic = 0u;
    TEST_ASSERT_EQUAL_INT(CAN_INV_ERR_NOT_CONFIGURED, can_inv_init(&cfg, true));
    cfg = make_cfg(500000u, 0u);
    cfg.version = 2u;
    TEST_ASSERT_EQUAL_INT(CAN_INV_ERR_NOT_CONFIGURED, can_inv_init(&cfg, true));
    cfg = make_cfg(333000u, 0u);
    TEST_ASSERT_EQUAL_INT(CAN_INV_ERR_NOT_CONFIGURED, can_inv_init(&cfg, true));
    cfg = make_cfg(500000u, 1u);
    TEST_ASSERT_EQUAL_INT(CAN_INV_ERR_NOT_CONFIGURED, can_inv_init(&cfg, true));
    TEST_ASSERT_TRUE(drv_fdcan_monitoring_mode());

    TEST_ASSERT_EQUAL_INT(CAN_INV_OK, can_inv_get_snapshot(&s));
    TEST_ASSERT_FALSE(s.configured);
    TEST_ASSERT_TRUE(s.bus_monitoring_mode);
    TEST_ASSERT_FALSE(s.transceiver_active);
    TEST_ASSERT_EQUAL_INT(CAN_INV_ERR_PARAM, can_inv_get_snapshot(NULL));
}

static void test_pd2_follows_polled_lv_state(void)
{
    bsp_flash_cfg_block_t cfg = make_cfg(500000u, 0u);
    static const safety_state_t states[6] = {
        SAFETY_STATE_SAFE_OFF, SAFETY_STATE_STANDBY_LV_OFF, SAFETY_STATE_LV_ENABLING,
        SAFETY_STATE_LV_ON, SAFETY_STATE_SHUTDOWN, SAFETY_STATE_FAULT_OFF
    };
    static const bool active[6] = { false, false, true, true, true, false };
    uint32_t i;
    can_inv_snapshot_t s;

    TEST_ASSERT_EQUAL_INT(CAN_INV_OK, can_inv_init(&cfg, true));
    TEST_ASSERT_FALSE(drv_fdcan_monitoring_mode());
    for (i = 0u; i < 6u; i++) {
        wp4_stub_set_safety_state(states[i]);
        can_inv_cycle(10u * i);
        TEST_ASSERT_EQUAL(active[i], can_inv_lv_active_effective());
        TEST_ASSERT_EQUAL(!active[i], bsp_pd2_is_standby());
        TEST_ASSERT_EQUAL_INT(CAN_INV_OK, can_inv_get_snapshot(&s));
        TEST_ASSERT_EQUAL(active[i], s.transceiver_active);
    }
    /* Invalid state value: treated as inactive (safer side). */
    wp4_stub_set_safety_state((safety_state_t)9);
    can_inv_cycle(100u);
    TEST_ASSERT_TRUE(bsp_pd2_is_standby());
}

static void test_supervision_checkin_each_cycle(void)
{
    bsp_flash_cfg_block_t cfg = make_cfg(250000u, 0u);

    TEST_ASSERT_EQUAL_INT(CAN_INV_OK, can_inv_init(&cfg, true));
    can_inv_cycle(10u);
    can_inv_cycle(20u);
    can_inv_cycle(30u);
    TEST_ASSERT_EQUAL_UINT32(3u, wp4_stub_checkin_count());
    TEST_ASSERT_EQUAL_UINT32(3u, wp4_stub_last_checkin_seq());
    TEST_ASSERT_EQUAL_UINT32(3u, can_inv_sequence());
    can_inv_note_upstream_activity(30u);
}

static void test_disable_only_when_tx_allowed(void)
{
    bsp_flash_cfg_block_t cfg = make_cfg(500000u, 0u);

    TEST_ASSERT_EQUAL_INT(CAN_INV_ERR_NOT_CONFIGURED, can_inv_init(NULL, false));
    TEST_ASSERT_EQUAL_INT(CAN_INV_ERR_NOT_CONFIGURED, can_inv_request_disable());

    TEST_ASSERT_EQUAL_INT(CAN_INV_OK, can_inv_init(&cfg, true));
    wp4_stub_set_safety_state(SAFETY_STATE_STANDBY_LV_OFF);
    TEST_ASSERT_EQUAL_INT(CAN_INV_OK, can_inv_request_disable());
    can_inv_cycle(10u);
    TEST_ASSERT_EQUAL_UINT32(0u, can_inv_tx_queued_count());

    wp4_stub_set_safety_state(SAFETY_STATE_LV_ON);
    can_inv_cycle(20u);
    TEST_ASSERT_EQUAL_UINT32(1u, can_inv_tx_queued_count());
    TEST_ASSERT_FALSE(inverter_if_send_disable() == false);
    can_inv_cycle(30u);
    TEST_ASSERT_EQUAL_UINT32(2u, can_inv_tx_queued_count());
}

static void test_clear_faults_gated_to_faulted(void)
{
    bsp_flash_cfg_block_t cfg = make_cfg(500000u, 0u);
    can_inv_frame_t f;

    TEST_ASSERT_EQUAL_INT(CAN_INV_ERR_NOT_CONFIGURED, can_inv_init(NULL, false));
    TEST_ASSERT_EQUAL_INT(CAN_INV_ERR_NOT_CONFIGURED, can_inv_request_clear_faults());

    TEST_ASSERT_EQUAL_INT(CAN_INV_OK, can_inv_init(&cfg, true));
    TEST_ASSERT_EQUAL_INT(CAN_INV_ERR_WRONG_STATE, can_inv_request_clear_faults());
    f = make_state_frame(1u, 0u, 0u, 0u, 0u);
    can_inv_on_rx(&f, 0u);
    can_inv_on_rx(NULL, 0u);
    TEST_ASSERT_EQUAL_INT(CAN_INV_ERR_WRONG_STATE, can_inv_request_clear_faults());

    f = make_state_frame(3u, 1u, 0u, 0u, 0u);
    can_inv_on_rx(&f, 0u); /* host stub tick stays 0 */
    can_inv_cycle(5u);
    TEST_ASSERT_EQUAL_INT(CAN_INV_ERR_WRONG_STATE, can_inv_request_clear_faults()); /* not LV_ON */
    wp4_stub_set_safety_state(SAFETY_STATE_LV_ON);
    TEST_ASSERT_EQUAL_INT(CAN_INV_OK, can_inv_request_clear_faults());
    can_inv_cycle(10u);
    TEST_ASSERT_EQUAL_UINT32(1u, can_inv_tx_queued_count());

    /* Faulted but not transmitted: clear accepted in LV_ON, then LV drops to FAULT_OFF
     * before the cycle, so the request is dropped (PD2 standby, no TX). */
    TEST_ASSERT_EQUAL_INT(CAN_INV_OK, can_inv_request_clear_faults());
    wp4_stub_set_safety_state(SAFETY_STATE_FAULT_OFF);
    can_inv_cycle(20u);
    TEST_ASSERT_EQUAL_UINT32(1u, can_inv_tx_queued_count());
}

static void test_eeprom_set_never_transmits_01a(void)
{
    bsp_flash_cfg_block_t cfg = make_cfg(500000u, 0u);

    TEST_ASSERT_EQUAL_INT(CAN_INV_OK, can_inv_init(&cfg, true));
    wp4_stub_set_safety_state(SAFETY_STATE_LV_ON);
    can_inv_cycle(0u);
    TEST_ASSERT_EQUAL_INT(CAN_INV_ERR_UNSUPPORTED, can_inv_eeprom_set(1u, 123, 50u));
    TEST_ASSERT_EQUAL_INT(CAN_INV_ERR_UNSUPPORTED, can_inv_eeprom_set(41u, -1, 0u));
    TEST_ASSERT_EQUAL_INT(CAN_INV_ERR_UNSUPPORTED, can_inv_eeprom_set(0u, 0, 0xFFFFFFFFu));
    can_inv_cycle(10u);
    TEST_ASSERT_EQUAL_UINT32(0u, can_inv_tx_eeprom_set_count());
    TEST_ASSERT_EQUAL_UINT32(0u, can_inv_tx_queued_count());
}

static void test_eeprom_get_timeout_bounds(void)
{
    bsp_flash_cfg_block_t cfg = make_cfg(500000u, 0u);
    can_inv_frame_t f;
    int32_t v = 0;

    TEST_ASSERT_EQUAL_UINT32(100u, CAN_INV_EEPROM_MAX_TIMEOUT_MS);
    TEST_ASSERT_EQUAL_INT(CAN_INV_OK, can_inv_init(&cfg, true));
    TEST_ASSERT_EQUAL_INT(CAN_INV_ERR_PARAM, can_inv_eeprom_get(1u, NULL, 50u));
    TEST_ASSERT_EQUAL_INT(CAN_INV_ERR_PARAM, can_inv_eeprom_get(1u, &v, 0u));
    TEST_ASSERT_EQUAL_INT(CAN_INV_ERR_PARAM, can_inv_eeprom_get(1u, &v, 101u));
    TEST_ASSERT_EQUAL_INT(CAN_INV_ERR_WRONG_STATE, can_inv_eeprom_get(1u, &v, 100u));
    f = make_state_frame(1u, 0u, 0u, 0u, 0u);
    can_inv_on_rx(&f, 0u);
    can_inv_cycle(0u); /* publish the snapshot that service reads */
    /* Phase A skeleton: validated request returns UNSUPPORTED until Phase B exchange. */
    TEST_ASSERT_EQUAL_INT(CAN_INV_ERR_TIMEOUT, can_inv_eeprom_get(1u, &v, 100u));
    TEST_ASSERT_EQUAL_INT(CAN_INV_ERR_PARAM, can_inv_eeprom_get(1u, &v, 101u));

    TEST_ASSERT_EQUAL_INT(CAN_INV_ERR_NOT_CONFIGURED, can_inv_init(NULL, false));
    TEST_ASSERT_EQUAL_INT(CAN_INV_ERR_NOT_CONFIGURED, can_inv_eeprom_get(1u, &v, 10u));
}

static void test_set_bus_config_gating(void)
{
    bsp_flash_cfg_block_t cfg = make_cfg(500000u, 0u);
    can_inv_bus_cfg_t b;
    can_inv_snapshot_t s;

    TEST_ASSERT_EQUAL_INT(CAN_INV_ERR_NOT_CONFIGURED, can_inv_init(NULL, false));
    b.bitrate_bps = (can_inv_bitrate_t)1000000;
    b.fd_enable = false;
    TEST_ASSERT_EQUAL_INT(CAN_INV_ERR_PARAM, can_inv_set_bus_config(NULL, true));
    TEST_ASSERT_EQUAL_INT(CAN_INV_ERR_LV_NOT_OFF, can_inv_set_bus_config(&b, false));
    b.fd_enable = true;
    TEST_ASSERT_EQUAL_INT(CAN_INV_ERR_UNSUPPORTED, can_inv_set_bus_config(&b, true));
    b.fd_enable = false;
    b.bitrate_bps = (can_inv_bitrate_t)800000;
    TEST_ASSERT_EQUAL_INT(CAN_INV_ERR_PARAM, can_inv_set_bus_config(&b, true));
    b.bitrate_bps = (can_inv_bitrate_t)1000000;
    TEST_ASSERT_EQUAL_INT(CAN_INV_OK, can_inv_set_bus_config(&b, true));
    can_inv_cycle(10u);
    TEST_ASSERT_EQUAL_INT(CAN_INV_OK, can_inv_get_snapshot(&s));
    TEST_ASSERT_TRUE(s.configured);
    TEST_ASSERT_EQUAL_UINT32(1000000u, s.bitrate_bps);
    TEST_ASSERT_FALSE(s.bus_monitoring_mode);
    (void)cfg;
}

static void test_inverter_if_disabled_false_on_telemetry_loss(void)
{
    bsp_flash_cfg_block_t cfg = make_cfg(500000u, 0u);
    can_inv_frame_t f;

    TEST_ASSERT_EQUAL_INT(CAN_INV_OK, can_inv_init(&cfg, true));
    TEST_ASSERT_FALSE(inverter_if_telemetry_present());
    TEST_ASSERT_FALSE(inverter_if_is_disabled_state());
    TEST_ASSERT_FALSE(inverter_if_fault_active());

    f = make_state_frame(1u, 0u, 0u, 0u, 0u);
    can_inv_on_rx(&f, 0u);
    can_inv_cycle(10u);
    TEST_ASSERT_TRUE(inverter_if_telemetry_present());
    TEST_ASSERT_TRUE(inverter_if_is_disabled_state());
    TEST_ASSERT_FALSE(inverter_if_fault_active());

    f = make_state_frame(2u, 0u, 0u, 0u, 0u);
    can_inv_on_rx(&f, 20u);
    can_inv_cycle(20u);
    TEST_ASSERT_FALSE(inverter_if_is_disabled_state());

    f = make_state_frame(3u, 0u, 0u, 0u, 0u);
    can_inv_on_rx(&f, 30u);
    can_inv_cycle(30u);
    TEST_ASSERT_TRUE(inverter_if_fault_active());
    TEST_ASSERT_FALSE(inverter_if_is_disabled_state());

    f = make_state_frame(6u, 0u, 0u, 0u, 0u);
    can_inv_on_rx(&f, 40u);
    can_inv_cycle(40u);
    TEST_ASSERT_TRUE(inverter_if_fault_active());

    f = make_state_frame(1u, 0x02u, 0u, 0u, 0u);
    can_inv_on_rx(&f, 50u);
    can_inv_cycle(50u);
    TEST_ASSERT_TRUE(inverter_if_fault_active()); /* latched fault bit */

    /* Telemetry goes stale: disabled must read false (WP2-ED-10). */
    can_inv_cycle(50u + CAN_INV_TELEMETRY_FRESH_MS + 1u);
    TEST_ASSERT_FALSE(inverter_if_telemetry_present());
    TEST_ASSERT_FALSE(inverter_if_is_disabled_state());
    TEST_ASSERT_FALSE(inverter_if_fault_active());
}

static void test_driver_rejects(void)
{
    can_inv_bit_timing_t t;
    can_inv_frame_t f;

    TEST_ASSERT_EQUAL_INT(DRV_FDCAN_ERR_PARAM, drv_fdcan_hw_init(NULL, true));
    TEST_ASSERT_TRUE(can_inv_bit_timing_lookup(500000u, &t));
    TEST_ASSERT_EQUAL_INT(DRV_FDCAN_OK, drv_fdcan_hw_init(&t, false));
    TEST_ASSERT_TRUE(can_inv_codec_encode_disable(&f));
    TEST_ASSERT_EQUAL_INT(DRV_FDCAN_ERR_TX_BLOCKED, drv_fdcan_send(&f));
    drv_fdcan_set_tx_allowed(true);
    TEST_ASSERT_EQUAL_INT(DRV_FDCAN_OK, drv_fdcan_send(&f));
    TEST_ASSERT_EQUAL_INT(DRV_FDCAN_ERR_PARAM, drv_fdcan_send(NULL));
    f.id = CAN_INV_ID_EEPROM_SET_LOCAL;
    TEST_ASSERT_EQUAL_INT(DRV_FDCAN_ERR_TX_BLOCKED, drv_fdcan_send(&f));
    TEST_ASSERT_EQUAL_UINT32(0u, drv_fdcan_tx_id_count(CAN_INV_ID_EEPROM_SET_LOCAL));
    TEST_ASSERT_EQUAL_UINT32(1u, drv_fdcan_tx_id_count(0x019u)); /* per-ID count (WP4-03) */
    TEST_ASSERT_EQUAL_UINT32(1u, drv_fdcan_tx_count());
    TEST_ASSERT_EQUAL_INT(DRV_FDCAN_OK, drv_fdcan_hw_init(&t, true));
    drv_fdcan_set_tx_allowed(true);
    (void)can_inv_codec_encode_disable(&f);
    TEST_ASSERT_EQUAL_INT(DRV_FDCAN_ERR_TX_BLOCKED, drv_fdcan_send(&f));
}


static void test_phase_a_branch_closure(void)
{
    bsp_flash_cfg_block_t cfg = make_cfg(500000u, 0u);
    can_inv_bit_timing_t t;
    can_inv_frame_t f;
    int32_t v = 0;

    /* on_rx ignores non-0x016 frames. */
    TEST_ASSERT_EQUAL_INT(CAN_INV_OK, can_inv_init(&cfg, true));
    f = make_state_frame(1u, 0u, 0u, 0u, 0u);
    f.id = 0x020u;
    can_inv_on_rx(&f, 0u);
    TEST_ASSERT_FALSE(inverter_if_telemetry_present());

    /* Cycle with no pending requests, and a pending disable while TX is blocked. */
    can_inv_cycle(10u);
    TEST_ASSERT_EQUAL_INT(CAN_INV_OK, can_inv_request_disable());
    wp4_stub_set_safety_state(SAFETY_STATE_STANDBY_LV_OFF);
    can_inv_cycle(20u);
    TEST_ASSERT_EQUAL_UINT32(0u, can_inv_tx_queued_count());

    /* Clear pending, then the inverter leaves FAULTED before the cycle: nothing encoded. */
    f = make_state_frame(3u, 0u, 0u, 0u, 0u);
    can_inv_on_rx(&f, 0u);
    can_inv_cycle(25u);
    wp4_stub_set_safety_state(SAFETY_STATE_LV_ON);
    TEST_ASSERT_EQUAL_INT(CAN_INV_OK, can_inv_request_clear_faults());
    f = make_state_frame(1u, 0u, 0u, 0u, 0u);
    can_inv_on_rx(&f, 0u);
    wp4_stub_set_safety_state(SAFETY_STATE_LV_ON);
    can_inv_cycle(30u);
    TEST_ASSERT_EQUAL_UINT32(1u, can_inv_tx_queued_count()); /* the pending disable */

    /* Fresh telemetry, state not ReadyToSwitch: EEPROM get refused. */
    f = make_state_frame(2u, 0u, 0u, 0u, 0u);
    can_inv_on_rx(&f, 0u);
    can_inv_cycle(31u);
    TEST_ASSERT_EQUAL_INT(CAN_INV_ERR_WRONG_STATE, can_inv_eeprom_get(1u, &v, 100u));

    /* Driver send before init is blocked. */
    TEST_ASSERT_TRUE(can_inv_bit_timing_lookup(125000u, &t));
    TEST_ASSERT_EQUAL_INT(DRV_FDCAN_OK, drv_fdcan_hw_init(&t, false));
}


static void test_supervision_handle_binding(void)
{
    bsp_flash_cfg_block_t cfg = make_cfg(500000u, 0u);
    supervision_handle_t bad;

    TEST_ASSERT_EQUAL_INT(CAN_INV_OK, can_inv_init(&cfg, true));
    /* Bound in setUp with the accepted token. */
    TEST_ASSERT_EQUAL_INT(CAN_INV_BIND_ERR_NULL, can_inv_bind_supervision_handle(NULL));
    bad.slot_token = 0u;
    TEST_ASSERT_EQUAL_INT(CAN_INV_BIND_ERR_INVALID, can_inv_bind_supervision_handle(&bad)); /* zero token */
    can_inv_cycle(10u);
    TEST_ASSERT_EQUAL_UINT32(1u, wp4_stub_checkin_count());
    TEST_ASSERT_EQUAL_UINT32(0u, wp4_stub_checkin_reject_count());
}

static void test_bus_config_cross_checks_polled_state(void)
{
    can_inv_bus_cfg_t b;

    b.bitrate_bps = CAN_INV_RATE_250K;
    b.fd_enable = false;
    wp4_stub_set_safety_state(SAFETY_STATE_LV_ON);
    TEST_ASSERT_EQUAL_INT(CAN_INV_ERR_LV_NOT_OFF, can_inv_set_bus_config(&b, true));
    wp4_stub_set_safety_state(SAFETY_STATE_LV_ENABLING);
    TEST_ASSERT_EQUAL_INT(CAN_INV_ERR_LV_NOT_OFF, can_inv_set_bus_config(&b, true));
    wp4_stub_set_safety_state(SAFETY_STATE_SHUTDOWN);
    TEST_ASSERT_EQUAL_INT(CAN_INV_ERR_LV_NOT_OFF, can_inv_set_bus_config(&b, true));
    wp4_stub_set_safety_state((safety_state_t)9);
    TEST_ASSERT_EQUAL_INT(CAN_INV_ERR_LV_NOT_OFF, can_inv_set_bus_config(&b, true));
    wp4_stub_set_safety_state(SAFETY_STATE_STANDBY_LV_OFF);
    TEST_ASSERT_EQUAL_INT(CAN_INV_OK, can_inv_set_bus_config(&b, true));
    can_inv_cycle(10u);
    wp4_stub_set_safety_state(SAFETY_STATE_FAULT_OFF);
    TEST_ASSERT_EQUAL_INT(CAN_INV_OK, can_inv_set_bus_config(&b, true));
    can_inv_cycle(20u);
    wp4_stub_set_safety_state(SAFETY_STATE_SAFE_OFF);
    TEST_ASSERT_EQUAL_INT(CAN_INV_OK, can_inv_set_bus_config(&b, true));
    can_inv_cycle(30u);
}


static void test_supervision_unbound_and_rejected(void)
{
    supervision_handle_t h;

    can_inv_test_unbind_supervision();
    TEST_ASSERT_EQUAL_INT(CAN_INV_BIND_ERR_NULL, can_inv_bind_supervision_handle(NULL));
    can_inv_cycle(10u);
    TEST_ASSERT_EQUAL_UINT32(0u, wp4_stub_checkin_count());
    TEST_ASSERT_EQUAL_UINT32(1u, can_inv_supervision_checkin_failures());

    h.slot_token = 0u; /* zero handle is invalid (supervision_if.h) */
    TEST_ASSERT_EQUAL_INT(CAN_INV_BIND_ERR_INVALID, can_inv_bind_supervision_handle(&h));
    can_inv_cycle(20u);
    TEST_ASSERT_EQUAL_UINT32(0u, wp4_stub_checkin_count());
    TEST_ASSERT_EQUAL_UINT32(0u, wp4_stub_checkin_reject_count());
    TEST_ASSERT_EQUAL_UINT32(2u, can_inv_supervision_checkin_failures());

    can_inv_test_unbind_supervision();
    h.slot_token = WP4_STUB_CAN_INV_TOKEN;
    TEST_ASSERT_EQUAL_INT(CAN_INV_BIND_OK, can_inv_bind_supervision_handle(&h));
    can_inv_cycle(30u);
    TEST_ASSERT_EQUAL_UINT32(1u, wp4_stub_checkin_count());
    TEST_ASSERT_EQUAL_UINT32(2u, can_inv_supervision_checkin_failures());
}


static void test_bind_distinct_rejections(void)
{
    supervision_handle_t h;
    supervision_handle_t z;

    h.slot_token = WP4_STUB_CAN_INV_TOKEN;
    z.slot_token = 0u;
    can_inv_test_unbind_supervision();
    TEST_ASSERT_EQUAL_INT(CAN_INV_BIND_ERR_NULL, can_inv_bind_supervision_handle(NULL));
    TEST_ASSERT_EQUAL_INT(CAN_INV_BIND_ERR_INVALID, can_inv_bind_supervision_handle(&z));
    wp4_stub_set_scheduler_started(true);
    TEST_ASSERT_EQUAL_INT(CAN_INV_BIND_ERR_SCHEDULER_STARTED, can_inv_bind_supervision_handle(&h));
    wp4_stub_set_scheduler_started(false);
    TEST_ASSERT_EQUAL_INT(CAN_INV_BIND_OK, can_inv_bind_supervision_handle(&h));
    TEST_ASSERT_EQUAL_INT(CAN_INV_BIND_ERR_ALREADY_BOUND, can_inv_bind_supervision_handle(&h));
    wp4_stub_set_scheduler_started(true);
    TEST_ASSERT_EQUAL_INT(CAN_INV_BIND_ERR_SCHEDULER_STARTED, can_inv_bind_supervision_handle(&h));
    wp4_stub_set_scheduler_started(false);
}

static void hook_leave_ready(void);

static uint32_t s_hook_cycles = 0u;
static bool s_hook_respond = false;

static void hook_cycle_and_maybe_respond(void)
{
    s_hook_cycles++;
    can_inv_cycle(s_hook_cycles * 10u);
    if (s_hook_respond && (fdcan_host_tx_log_id_count(CAN_INV_ID_EEPROM_GET_TX) != 0u)) {
        can_inv_frame_t r;
        (void)memset(&r, 0, sizeof(r));
        r.id = CAN_INV_ID_EEPROM_GET_RSP_RX;
        r.dlc = 8u;
        fdcan_host_rx_push(&r);
        can_inv_rx_isr();
        s_hook_respond = false;
    }
}

static void phase_b_ready(void)
{
    bsp_flash_cfg_block_t cfg = make_cfg(500000u, 0u);
    can_inv_frame_t f = make_state_frame(1u, 0u, 0u, 0u, 0u);

    TEST_ASSERT_EQUAL_INT(CAN_INV_OK, can_inv_init(&cfg, true));
    wp4_stub_set_safety_state(SAFETY_STATE_LV_ON);
    can_inv_on_rx(&f, 0u);
    can_inv_cycle(0u);
}

static void test_driver_register_init(void)
{
    can_inv_bit_timing_t t;

    TEST_ASSERT_TRUE(can_inv_bit_timing_lookup(500000u, &t));
    TEST_ASSERT_EQUAL_INT(DRV_FDCAN_OK, drv_fdcan_hw_init(&t, true));
    TEST_ASSERT_TRUE(drv_fdcan_monitoring_mode());
    TEST_ASSERT_EQUAL_HEX32(0x00090C01u, fdcan_host_reg(0x4000A000u + 0x1Cu));
    TEST_ASSERT_BITS_HIGH(0x40u, fdcan_host_reg(0x4000A800u + 0x04u)); /* CCFG.BCC */
    TEST_ASSERT_BITS_LOW(0x000F0000u, fdcan_host_reg(0x4000A800u + 0x04u)); /* CDIV = 0 */
    TEST_ASSERT_BITS_HIGH(0x100u, fdcan_host_reg(0x58024400u + 0xECu)); /* FDCANEN */
    TEST_ASSERT_BITS_HIGH((1u << 19) | (1u << 21), fdcan_host_reg(0xE000E100u));
    TEST_ASSERT_FALSE(drv_fdcan_init_mode());
    TEST_ASSERT_EQUAL_INT(DRV_FDCAN_OK, drv_fdcan_hw_init(&t, false));
    TEST_ASSERT_FALSE(drv_fdcan_monitoring_mode());
}

static void test_driver_init_timeout(void)
{
    can_inv_bit_timing_t t;

    TEST_ASSERT_TRUE(can_inv_bit_timing_lookup(500000u, &t));
    fdcan_host_init_stuck(0u, true);
    TEST_ASSERT_EQUAL_INT(DRV_FDCAN_ERR_HW_TIMEOUT, drv_fdcan_hw_init(&t, false));
    TEST_ASSERT_TRUE(drv_fdcan_hw_faulted());
    /* Latched until reset: a later init is refused. */
    fdcan_host_reset();
    fdcan_host_init_stuck(3u, false);
    TEST_ASSERT_EQUAL_INT(DRV_FDCAN_ERR_HW_TIMEOUT, drv_fdcan_hw_init(&t, false));
    drv_fdcan_test_reset_hw_fault();
    fdcan_host_init_stuck(3u, false);
    TEST_ASSERT_EQUAL_INT(DRV_FDCAN_OK, drv_fdcan_hw_init(&t, false));
}

static void test_driver_tx_fifo_full_and_rx_pop(void)
{
    can_inv_bit_timing_t t;
    can_inv_frame_t f;
    can_inv_frame_t r;
    uint32_t i;

    TEST_ASSERT_TRUE(can_inv_bit_timing_lookup(250000u, &t));
    TEST_ASSERT_EQUAL_INT(DRV_FDCAN_OK, drv_fdcan_hw_init(&t, false));
    drv_fdcan_set_tx_allowed(true);
    TEST_ASSERT_TRUE(can_inv_codec_encode_disable(&f));
    fdcan_host_tx_set_full(true);
    TEST_ASSERT_EQUAL_INT(DRV_FDCAN_ERR_FIFO_FULL, drv_fdcan_send(&f));
    fdcan_host_tx_set_full(false);
    for (i = 0u; i < 3u; i++) {
        TEST_ASSERT_EQUAL_INT(DRV_FDCAN_OK, drv_fdcan_send(&f));
    }
    TEST_ASSERT_EQUAL_UINT32(3u, fdcan_host_tx_log_count());
    TEST_ASSERT_TRUE(fdcan_host_tx_log_get(0u, &r));
    TEST_ASSERT_EQUAL_HEX32(0x019u, r.id);
    TEST_ASSERT_EQUAL_UINT8(5u, r.dlc);

    TEST_ASSERT_FALSE(drv_fdcan_rx_pop(&r));
    TEST_ASSERT_FALSE(drv_fdcan_rx_pop(NULL));
    f = make_state_frame(2u, 0x78u, 0x56u, 0x34u, 0x12u);
    f.extended = true;
    fdcan_host_rx_push(&f);
    f.extended = false;
    f.remote = true;
    fdcan_host_rx_push(&f);
    f.remote = false;
    f.fd = true;
    fdcan_host_rx_push(&f);
    fdcan_host_rx_push(NULL);
    TEST_ASSERT_TRUE(drv_fdcan_rx_pop(&r));
    TEST_ASSERT_TRUE(r.extended);
    TEST_ASSERT_TRUE(drv_fdcan_rx_pop(&r));
    TEST_ASSERT_TRUE(r.remote);
    TEST_ASSERT_TRUE(drv_fdcan_rx_pop(&r));
    TEST_ASSERT_TRUE(r.fd);
    TEST_ASSERT_FALSE(drv_fdcan_rx_pop(&r));

    fdcan_host_set_error_counts(0x12u, 0x34u);
    TEST_ASSERT_EQUAL_UINT8(0x12u, drv_fdcan_tec());
    TEST_ASSERT_EQUAL_UINT8(0x34u, drv_fdcan_rec());
    drv_fdcan_start_bus_off_recovery(); /* not in INIT: no change */
    fdcan_host_set_bus_off(true);
    TEST_ASSERT_TRUE(drv_fdcan_bus_off());
    TEST_ASSERT_TRUE(drv_fdcan_init_mode());
    TEST_ASSERT_EQUAL_INT(DRV_FDCAN_ERR_TX_BLOCKED, drv_fdcan_send(&f));
    drv_fdcan_err_isr();
}

static void test_rx_isr_queue_to_cycle(void)
{
    can_inv_snapshot_t s;
    can_inv_frame_t f;
    uint32_t i;

    phase_b_ready();
    f = make_state_frame(3u, 0x01u, 0x00u, 0u, 0u);
    fdcan_host_rx_push(&f);
    can_inv_rx_isr();
    can_inv_cycle(10u);
    TEST_ASSERT_EQUAL_INT(CAN_INV_OK, can_inv_get_snapshot(&s));
    TEST_ASSERT_EQUAL_INT(CAN_INV_STATE_FAULTED, s.inv_state);

    for (i = 0u; i < 16u; i++) {
        fdcan_host_rx_push(&f);
        can_inv_rx_isr();
    }
    /* 17th frame finds the queue full. */
    fdcan_host_rx_push(&f);
    can_inv_rx_isr();
    TEST_ASSERT_EQUAL_UINT32(1u, can_inv_rx_queue_drops());
    can_inv_cycle(20u);
    TEST_ASSERT_EQUAL_UINT32(1u, can_inv_rx_queue_drops());
    can_inv_err_isr();
}

static void test_bus_off_recovery(void)
{
    can_inv_snapshot_t s;

    phase_b_ready();
    fdcan_host_set_bus_off(true);
    can_inv_cycle(10u);
    TEST_ASSERT_EQUAL_INT(CAN_INV_OK, can_inv_get_snapshot(&s));
    TEST_ASSERT_EQUAL_UINT32(1u, s.bus_off_count);
    TEST_ASSERT_FALSE(drv_fdcan_init_mode()); /* recovery started: INIT cleared */
    can_inv_cycle(20u); /* still bus-off, INIT already clear */
    fdcan_host_set_bus_off(false);
    can_inv_cycle(30u);
    TEST_ASSERT_EQUAL_INT(CAN_INV_OK, can_inv_get_snapshot(&s));
    TEST_ASSERT_EQUAL_UINT32(1u, s.bus_off_count);
    fdcan_host_set_bus_off(true);
    can_inv_cycle(40u);
    fdcan_host_set_bus_off(true); /* INIT set again while recovering */
    /* force INIT set while still bus off */
    TEST_ASSERT_EQUAL_INT(CAN_INV_OK, can_inv_get_snapshot(&s));
    TEST_ASSERT_EQUAL_UINT32(2u, s.bus_off_count);
}

static void test_stale_upstream_requests_disable(void)
{
    phase_b_ready();
    can_inv_note_upstream_activity(0u);
    can_inv_cycle(1000u);
    TEST_ASSERT_FALSE(can_inv_upstream_stale());
    TEST_ASSERT_EQUAL_UINT32(0u, wp4_stub_disable_request_count());
    can_inv_cycle(1001u);
    TEST_ASSERT_TRUE(can_inv_upstream_stale());
    TEST_ASSERT_EQUAL_UINT32(1u, wp4_stub_disable_request_count());
    TEST_ASSERT_EQUAL_UINT32(1u, fdcan_host_tx_log_id_count(0x019u));
    can_inv_cycle(1050u);
    TEST_ASSERT_EQUAL_UINT32(1u, fdcan_host_tx_log_id_count(0x019u));
    can_inv_cycle(1101u);
    TEST_ASSERT_EQUAL_UINT32(2u, fdcan_host_tx_log_id_count(0x019u));
    TEST_ASSERT_EQUAL_UINT32(1u, wp4_stub_disable_request_count());
    can_inv_note_upstream_activity(1102u);
    can_inv_cycle(1110u);
    TEST_ASSERT_FALSE(can_inv_upstream_stale());
    can_inv_cycle(1200u);
    TEST_ASSERT_EQUAL_UINT32(2u, fdcan_host_tx_log_id_count(0x019u));
}

static void test_stale_disable_retries_when_tx_blocked(void)
{
    bsp_flash_cfg_block_t cfg = make_cfg(500000u, 0u);

    TEST_ASSERT_EQUAL_INT(CAN_INV_OK, can_inv_init(&cfg, true));
    wp4_stub_set_safety_state(SAFETY_STATE_SAFE_OFF); /* TX not allowed */
    can_inv_note_upstream_activity(0u);
    can_inv_cycle(2000u);
    TEST_ASSERT_TRUE(can_inv_upstream_stale());
    TEST_ASSERT_EQUAL_UINT32(0u, fdcan_host_tx_log_id_count(0x019u));
    wp4_stub_set_safety_state(SAFETY_STATE_LV_ON);
    can_inv_cycle(2010u);
    TEST_ASSERT_EQUAL_UINT32(1u, fdcan_host_tx_log_id_count(0x019u));
}

static void test_eeprom_get_exchange(void)
{
    int32_t v = 7;
    can_inv_frame_t f;

    phase_b_ready();
    s_hook_cycles = 0u;
    s_hook_respond = true;
    wp4_stub_set_delay_hook(hook_cycle_and_maybe_respond);
    TEST_ASSERT_EQUAL_INT(CAN_INV_ERR_UNSUPPORTED, can_inv_eeprom_get(5u, &v, 100u));
    TEST_ASSERT_EQUAL_INT32(7, v); /* value not decoded: 0x01D layout UNVERIFIED */
    TEST_ASSERT_EQUAL_UINT32(1u, fdcan_host_tx_log_id_count(CAN_INV_ID_EEPROM_GET_TX));
    TEST_ASSERT_TRUE(fdcan_host_tx_log_get(fdcan_host_tx_log_count() - 1u, &f));
    TEST_ASSERT_EQUAL_UINT8(8u, f.dlc);
    TEST_ASSERT_EQUAL_UINT8(5u, f.data[0]);

    /* No response: timeout, then a later request is accepted again. */
    s_hook_respond = false;
    TEST_ASSERT_EQUAL_INT(CAN_INV_ERR_TIMEOUT, can_inv_eeprom_get(5u, &v, 20u));
    TEST_ASSERT_EQUAL_INT(CAN_INV_ERR_QUEUE_FULL, can_inv_eeprom_get(5u, &v, 20u));
    can_inv_cycle(900u); /* can_inv retires the cancelled request */
    s_hook_respond = true;
    TEST_ASSERT_EQUAL_INT(CAN_INV_ERR_UNSUPPORTED, can_inv_eeprom_get(6u, &v, 100u));
    wp4_stub_set_delay_hook(NULL);
}

static void test_eeprom_get_bus_off_and_state_change(void)
{
    int32_t v = 0;

    phase_b_ready();
    fdcan_host_set_bus_off(true);
    can_inv_cycle(10u); /* publish bus-off into the snapshot */
    TEST_ASSERT_EQUAL_INT(CAN_INV_ERR_BUS_OFF, can_inv_eeprom_get(1u, &v, 10u));
    fdcan_host_set_bus_off(false);
    can_inv_cycle(5u);

    /* Inverter leaves ReadyToSwitch before can_inv sends: request fails WRONG_STATE. */
    s_hook_cycles = 0u;
    wp4_stub_set_delay_hook(hook_leave_ready);
    TEST_ASSERT_EQUAL_INT(CAN_INV_ERR_WRONG_STATE, can_inv_eeprom_get(1u, &v, 50u));
    wp4_stub_set_delay_hook(NULL);
}

static void hook_leave_ready(void)
{
    can_inv_frame_t f = make_state_frame(2u, 0u, 0u, 0u, 0u);

    can_inv_on_rx(&f, 0u);
    can_inv_cycle(1u);
}

static void hook_cycle_only(void);

static void test_phase_b_branch_closure(void)
{
    can_inv_bit_timing_t t;
    can_inv_frame_t f;
    can_inv_frame_t r;
    supervision_handle_t h;
    int32_t v = 0;
    uint32_t i;

    /* Rejected check-in with a bound, non-accepted token. */
    can_inv_test_unbind_supervision();
    h.slot_token = 0x1234u;
    TEST_ASSERT_EQUAL_INT(CAN_INV_BIND_OK, can_inv_bind_supervision_handle(&h));
    can_inv_cycle(10u);
    TEST_ASSERT_EQUAL_UINT32(1u, wp4_stub_checkin_reject_count());
    can_inv_test_unbind_supervision();
    h.slot_token = WP4_STUB_CAN_INV_TOKEN;
    TEST_ASSERT_EQUAL_INT(CAN_INV_BIND_OK, can_inv_bind_supervision_handle(&h));

    /* 0x01D with no outstanding request is ignored. */
    phase_b_ready();
    (void)memset(&r, 0, sizeof(r));
    r.id = CAN_INV_ID_EEPROM_GET_RSP_RX;
    r.dlc = 8u;
    can_inv_on_rx(&r, 0u);

    /* Bus-off still set and INIT set again while recovering. */
    fdcan_host_set_bus_off(true);
    can_inv_cycle(10u);
    fdcan_host_set_init_bit(true);
    can_inv_cycle(20u);
    TEST_ASSERT_FALSE(drv_fdcan_init_mode());
    fdcan_host_set_bus_off(false);

    /* INIT set while not bus-off blocks TX. */
    TEST_ASSERT_TRUE(can_inv_bit_timing_lookup(500000u, &t));
    TEST_ASSERT_EQUAL_INT(DRV_FDCAN_OK, drv_fdcan_hw_init(&t, false));
    drv_fdcan_set_tx_allowed(true);
    TEST_ASSERT_TRUE(can_inv_codec_encode_disable(&f));
    fdcan_host_set_init_bit(true);
    TEST_ASSERT_EQUAL_INT(DRV_FDCAN_ERR_TX_BLOCKED, drv_fdcan_send(&f));
    fdcan_host_set_init_bit(false);

    /* enter_init timeout: INIT clear and never follows. Latches the HW fault. */
    fdcan_host_init_stuck(0u, true);
    TEST_ASSERT_EQUAL_INT(DRV_FDCAN_ERR_HW_TIMEOUT, drv_fdcan_hw_init(&t, false));
    fdcan_host_reset();
    drv_fdcan_test_reset_hw_fault(); /* model a reset before the next init */
    can_inv_test_reset_hw_fault();

    /* ISR stops at the queue depth when the FIFO reports more frames. */
    phase_b_ready();
    f = make_state_frame(1u, 0u, 0u, 0u, 0u);
    for (i = 0u; i < 16u; i++) {
        fdcan_host_rx_push(&f);
    }
    fdcan_host_set_rx_fill_raw(17u);
    can_inv_rx_isr();
    can_inv_cycle(30u);

    /* EEPROM request cancelled before it was sent (TX blocked), and send failure. */
    phase_b_ready();
    wp4_stub_set_safety_state(SAFETY_STATE_SAFE_OFF);
    can_inv_cycle(40u);
    wp4_stub_set_delay_hook(hook_cycle_only);
    TEST_ASSERT_EQUAL_INT(CAN_INV_ERR_TIMEOUT, can_inv_eeprom_get(1u, &v, 30u));
    wp4_stub_set_delay_hook(NULL);
    can_inv_cycle(50u);
}

static void hook_cycle_only(void)
{
    can_inv_cycle(45u);
}

/* WP4-03: per-ID TX counter really counts, so the 0x01A assertion can fail. */
static void test_tx_id_counter_counts_per_id(void)
{
    bsp_flash_cfg_block_t cfg = make_cfg(500000u, 0u);
    can_inv_frame_t f;

    TEST_ASSERT_EQUAL_INT(CAN_INV_OK, can_inv_init(&cfg, true));
    wp4_stub_set_safety_state(SAFETY_STATE_LV_ON);
    can_inv_cycle(0u);
    TEST_ASSERT_EQUAL_UINT32(0u, drv_fdcan_tx_id_count(0x019u));
    TEST_ASSERT_EQUAL_INT(CAN_INV_OK, can_inv_request_disable());
    can_inv_cycle(10u);
    TEST_ASSERT_EQUAL_UINT32(1u, drv_fdcan_tx_id_count(0x019u));
    TEST_ASSERT_EQUAL_UINT32(1u, fdcan_host_tx_log_id_count(0x019u));
    TEST_ASSERT_EQUAL_UINT32(0u, can_inv_tx_eeprom_set_count());
    TEST_ASSERT_EQUAL_UINT32(0u, drv_fdcan_tx_id_count(0x800u)); /* out of range */

    /* A 0x01A frame is rejected by the TX guard and is not counted. */
    (void)memset(&f, 0, sizeof(f));
    f.id = CAN_INV_ID_EEPROM_SET_LOCAL;
    f.dlc = 8u;
    drv_fdcan_set_tx_allowed(true);
    TEST_ASSERT_EQUAL_INT(DRV_FDCAN_ERR_TX_BLOCKED, drv_fdcan_send(&f));
    TEST_ASSERT_EQUAL_UINT32(0u, drv_fdcan_tx_id_count(CAN_INV_ID_EEPROM_SET_LOCAL));
}

/* WP4-02a: service queues; can_inv applies; LV-off re-checked right before reinit. */
static void test_bus_config_queued_and_rechecked(void)
{
    bsp_flash_cfg_block_t cfg = make_cfg(500000u, 0u);
    can_inv_bus_cfg_t b;
    can_inv_snapshot_t s;

    TEST_ASSERT_EQUAL_INT(CAN_INV_OK, can_inv_init(&cfg, true));
    b.bitrate_bps = CAN_INV_RATE_1000K;
    b.fd_enable = false;
    wp4_stub_set_safety_state(SAFETY_STATE_SAFE_OFF);
    TEST_ASSERT_EQUAL_INT(CAN_INV_OK, can_inv_set_bus_config(&b, true));
    TEST_ASSERT_EQUAL_INT(CAN_INV_ERR_QUEUE_FULL, can_inv_set_bus_config(&b, true));
    /* Not applied until the can_inv cycle runs. */
    TEST_ASSERT_EQUAL_INT(CAN_INV_OK, can_inv_get_snapshot(&s));
    TEST_ASSERT_EQUAL_UINT32(500000u, s.bitrate_bps);
    can_inv_cycle(10u);
    TEST_ASSERT_EQUAL_INT(CAN_INV_OK, can_inv_get_snapshot(&s));
    TEST_ASSERT_EQUAL_UINT32(1000000u, s.bitrate_bps);

    /* LV turns on between queueing and the cycle: request dropped, no reinit. */
    b.bitrate_bps = CAN_INV_RATE_250K;
    TEST_ASSERT_EQUAL_INT(CAN_INV_OK, can_inv_set_bus_config(&b, true));
    wp4_stub_set_safety_state(SAFETY_STATE_LV_ON);
    can_inv_cycle(20u);
    TEST_ASSERT_EQUAL_INT(CAN_INV_OK, can_inv_get_snapshot(&s));
    TEST_ASSERT_EQUAL_UINT32(1000000u, s.bitrate_bps);
    /* Slot retired, so a new request is accepted. */
    wp4_stub_set_safety_state(SAFETY_STATE_SAFE_OFF);
    TEST_ASSERT_EQUAL_INT(CAN_INV_OK, can_inv_set_bus_config(&b, true));
    can_inv_cycle(30u);
    TEST_ASSERT_EQUAL_INT(CAN_INV_OK, can_inv_get_snapshot(&s));
    TEST_ASSERT_EQUAL_UINT32(250000u, s.bitrate_bps);
}

/* WP4-02b: snapshot stays consistent across reads and sequence advances. */
static void test_snapshot_seqlock_consistent(void)
{
    bsp_flash_cfg_block_t cfg = make_cfg(500000u, 0u);
    can_inv_snapshot_t a;
    can_inv_snapshot_t b;
    can_inv_frame_t f;

    TEST_ASSERT_EQUAL_INT(CAN_INV_ERR_PARAM, can_inv_get_snapshot(NULL));
    TEST_ASSERT_EQUAL_INT(CAN_INV_OK, can_inv_init(&cfg, true));
    f = make_state_frame(1u, 0u, 0u, 0u, 0u);
    can_inv_on_rx(&f, 0u);
    can_inv_cycle(10u);
    TEST_ASSERT_EQUAL_INT(CAN_INV_OK, can_inv_get_snapshot(&a));
    TEST_ASSERT_EQUAL_INT(CAN_INV_OK, can_inv_get_snapshot(&b));
    TEST_ASSERT_EQUAL_UINT32(a.sequence, b.sequence);
    TEST_ASSERT_EQUAL_INT(a.inv_state, b.inv_state);
    TEST_ASSERT_EQUAL_INT(CAN_INV_STATE_READY_TO_SWITCH, a.inv_state);
    can_inv_cycle(20u);
    TEST_ASSERT_EQUAL_INT(CAN_INV_OK, can_inv_get_snapshot(&b));
    TEST_ASSERT_EQUAL_UINT32(a.sequence + 1u, b.sequence);
}

/* AC-W4-01 (1): disabled only for ReadyToSwitch with fresh telemetry. */
static void test_disabled_state_only_ready_to_switch_fresh(void)
{
    bsp_flash_cfg_block_t cfg = make_cfg(500000u, 0u);
    can_inv_frame_t f;

    TEST_ASSERT_EQUAL_INT(CAN_INV_OK, can_inv_init(&cfg, true));
    f = make_state_frame(0u, 0u, 0u, 0u, 0u); /* Init */
    can_inv_on_rx(&f, 0u);
    can_inv_cycle(10u);
    TEST_ASSERT_TRUE(inverter_if_telemetry_present());
    TEST_ASSERT_FALSE(inverter_if_is_disabled_state());

    f = make_state_frame(3u, 0u, 0u, 0u, 0u); /* Faulted */
    can_inv_on_rx(&f, 20u);
    can_inv_cycle(20u);
    TEST_ASSERT_FALSE(inverter_if_is_disabled_state());

    f = make_state_frame(1u, 0u, 0u, 0u, 0u); /* ReadyToSwitch */
    can_inv_on_rx(&f, 30u);
    can_inv_cycle(30u);
    TEST_ASSERT_TRUE(inverter_if_is_disabled_state());

    can_inv_cycle(30u + CAN_INV_TELEMETRY_FRESH_MS + 1u); /* stale */
    TEST_ASSERT_FALSE(inverter_if_telemetry_present());
    TEST_ASSERT_FALSE(inverter_if_is_disabled_state());
}

/* AC-W4-01 (2) and WP4-04: Clear Faults only on explicit command, LV_ON, fresh, Faulted. */
static void test_clear_faults_policy(void)
{
    bsp_flash_cfg_block_t cfg = make_cfg(500000u, 0u);
    can_inv_frame_t f;

    TEST_ASSERT_EQUAL_INT(CAN_INV_OK, can_inv_init(&cfg, true));
    f = make_state_frame(3u, 1u, 0u, 0u, 0u);
    can_inv_on_rx(&f, 0u);

    /* No explicit command: nothing sent in LV_ON with fresh Faulted telemetry. */
    wp4_stub_set_safety_state(SAFETY_STATE_LV_ON);
    can_inv_cycle(10u);
    can_inv_cycle(20u);
    TEST_ASSERT_EQUAL_UINT32(0u, fdcan_host_tx_log_id_count(0x019u));

    /* FAULT_OFF: command rejected, nothing sent. */
    wp4_stub_set_safety_state(SAFETY_STATE_FAULT_OFF);
    can_inv_cycle(30u);
    TEST_ASSERT_EQUAL_INT(CAN_INV_ERR_WRONG_STATE, can_inv_request_clear_faults());
    can_inv_cycle(40u);
    TEST_ASSERT_EQUAL_UINT32(0u, fdcan_host_tx_log_id_count(0x019u));

    /* LV_ON, command accepted, telemetry stale before the cycle: not sent. */
    wp4_stub_set_safety_state(SAFETY_STATE_LV_ON);
    can_inv_on_rx(&f, 50u);
    can_inv_cycle(50u);
    TEST_ASSERT_EQUAL_INT(CAN_INV_OK, can_inv_request_clear_faults());
    can_inv_cycle(50u + CAN_INV_TELEMETRY_FRESH_MS + 1u);
    TEST_ASSERT_EQUAL_UINT32(0u, fdcan_host_tx_log_id_count(0x019u));

    /* LV_ON + fresh + Faulted + explicit command: sent once. */
    can_inv_on_rx(&f, 2000u);
    can_inv_cycle(2000u);
    TEST_ASSERT_EQUAL_INT(CAN_INV_OK, can_inv_request_clear_faults());
    can_inv_cycle(2010u);
    TEST_ASSERT_EQUAL_UINT32(1u, fdcan_host_tx_log_id_count(0x019u));
    can_inv_cycle(2020u); /* not repeated */
    TEST_ASSERT_EQUAL_UINT32(1u, fdcan_host_tx_log_id_count(0x019u));

    /* WP4-12: LV_ON -> SHUTDOWN between the accepted request and the cycle.
     * The cycle re-checks LV_ON and drops the request. SHUTDOWN still allows TX,
     * so a dropped LV_ON check would transmit 0x019. */
    can_inv_on_rx(&f, 2030u);
    can_inv_cycle(2030u);
    TEST_ASSERT_EQUAL_INT(CAN_INV_OK, can_inv_request_clear_faults());
    wp4_stub_set_safety_state(SAFETY_STATE_SHUTDOWN);
    can_inv_cycle(2040u);
    TEST_ASSERT_EQUAL_UINT32(1u, fdcan_host_tx_log_id_count(0x019u));
}

/* Branch closure: seqlock retry, invalid queued bitrate, clear request with fresh non-Faulted. */
static void test_review_branch_closure(void)
{
    bsp_flash_cfg_block_t cfg = make_cfg(500000u, 0u);
    can_inv_bus_cfg_t b;
    can_inv_snapshot_t s;
    can_inv_frame_t f;

    TEST_ASSERT_EQUAL_INT(CAN_INV_OK, can_inv_init(&cfg, true));
    can_inv_test_seqlock_disturb(1u);
    TEST_ASSERT_EQUAL_INT(CAN_INV_OK, can_inv_get_snapshot(&s));
    can_inv_test_seqlock_disturb(2u);
    TEST_ASSERT_EQUAL_INT(CAN_INV_OK, can_inv_get_snapshot(&s));
    TEST_ASSERT_TRUE(s.configured);

    b.bitrate_bps = CAN_INV_RATE_250K;
    b.fd_enable = false;
    wp4_stub_set_safety_state(SAFETY_STATE_SAFE_OFF);
    TEST_ASSERT_EQUAL_INT(CAN_INV_OK, can_inv_set_bus_config(&b, true));
    can_inv_test_set_cfg_bitrate(800000u); /* corrupted slot: lookup fails, no reinit */
    can_inv_cycle(10u);
    TEST_ASSERT_EQUAL_INT(CAN_INV_OK, can_inv_get_snapshot(&s));
    TEST_ASSERT_EQUAL_UINT32(500000u, s.bitrate_bps);

    f = make_state_frame(1u, 0u, 0u, 0u, 0u);
    can_inv_on_rx(&f, 20u);
    can_inv_cycle(20u);
    wp4_stub_set_safety_state(SAFETY_STATE_LV_ON);
    TEST_ASSERT_EQUAL_INT(CAN_INV_ERR_WRONG_STATE, can_inv_request_clear_faults());
}


/* ---------------- WP4 delta: INIT timeout fail-safe, WP4-07/08/09 ---------------- */

static void assert_all_apis_not_configured(void)
{
    can_inv_snapshot_t s;
    can_inv_bus_cfg_t b;
    int32_t v = 0;

    b.bitrate_bps = CAN_INV_RATE_250K;
    b.fd_enable = false;
    TEST_ASSERT_EQUAL_INT(CAN_INV_ERR_NOT_CONFIGURED, can_inv_get_snapshot(&s));
    TEST_ASSERT_EQUAL_INT(CAN_INV_ERR_NOT_CONFIGURED, can_inv_get_snapshot(NULL));
    TEST_ASSERT_EQUAL_INT(CAN_INV_ERR_NOT_CONFIGURED, can_inv_request_disable());
    TEST_ASSERT_EQUAL_INT(CAN_INV_ERR_NOT_CONFIGURED, can_inv_request_clear_faults());
    TEST_ASSERT_EQUAL_INT(CAN_INV_ERR_NOT_CONFIGURED, can_inv_eeprom_get(1u, &v, 10u));
    TEST_ASSERT_EQUAL_INT(CAN_INV_ERR_NOT_CONFIGURED, can_inv_eeprom_get(1u, NULL, 0u));
    TEST_ASSERT_EQUAL_INT(CAN_INV_ERR_NOT_CONFIGURED, can_inv_eeprom_set(1u, 0, 10u));
    wp4_stub_set_safety_state(SAFETY_STATE_SAFE_OFF);
    TEST_ASSERT_EQUAL_INT(CAN_INV_ERR_NOT_CONFIGURED, can_inv_set_bus_config(&b, true));
    TEST_ASSERT_EQUAL_INT(CAN_INV_ERR_NOT_CONFIGURED, can_inv_set_bus_config(NULL, true));
}

/* Leaving INIT never completes during can_inv_init (peripheral stays in INIT). */
static void test_init_timeout_leave_init_fail_safe(void)
{
    bsp_flash_cfg_block_t cfg = make_cfg(500000u, 0u);
    can_inv_frame_t f = make_state_frame(1u, 0u, 0u, 0u, 0u);

    fdcan_host_init_stuck(0u, true);
    TEST_ASSERT_EQUAL_INT(CAN_INV_ERR_NOT_CONFIGURED, can_inv_init(&cfg, true));
    fdcan_host_init_stuck(0u, false);
    TEST_ASSERT_TRUE(drv_fdcan_hw_faulted());
    TEST_ASSERT_TRUE(drv_fdcan_init_mode());
    TEST_ASSERT_EQUAL_UINT32(1u, wp4_stub_shutdown_count());
    TEST_ASSERT_EQUAL_UINT32(1u, wp4_stub_disable_request_count());

    wp4_stub_set_safety_state(SAFETY_STATE_LV_ON);
    can_inv_on_rx(&f, 0u);
    (void)can_inv_request_disable();
    can_inv_cycle(10u);
    can_inv_cycle(20u);
    TEST_ASSERT_EQUAL_UINT32(0u, fdcan_host_tx_log_count());
    TEST_ASSERT_EQUAL_UINT32(0u, wp4_stub_checkin_count());

    /* Even if INIT is forced clear, TX stays blocked. */
    fdcan_host_set_init_bit(false);
    (void)can_inv_request_disable();
    can_inv_cycle(30u);
    can_inv_cycle(40u);
    TEST_ASSERT_FALSE(drv_fdcan_init_mode());
    TEST_ASSERT_EQUAL_UINT32(0u, fdcan_host_tx_log_count());
    TEST_ASSERT_EQUAL_UINT32(0u, wp4_stub_checkin_count());
    TEST_ASSERT_EQUAL_UINT32(1u, wp4_stub_disable_request_count());
    TEST_ASSERT_EQUAL_UINT32(1u, wp4_stub_shutdown_count());
    assert_all_apis_not_configured();

    /* A repeated can_inv_init() does not clear the latch or repeat the Disable. */
    TEST_ASSERT_EQUAL_INT(CAN_INV_ERR_NOT_CONFIGURED, can_inv_init(&cfg, true));
    TEST_ASSERT_EQUAL_UINT32(1u, wp4_stub_disable_request_count());
    TEST_ASSERT_EQUAL_UINT32(1u, wp4_stub_shutdown_count());
    assert_all_apis_not_configured();
}

/* Entering INIT never completes during a bus-config reconfigure while running. */
static void test_reconfigure_timeout_enter_init_fail_safe(void)
{
    bsp_flash_cfg_block_t cfg = make_cfg(500000u, 0u);
    can_inv_bus_cfg_t b;
    can_inv_frame_t f = make_state_frame(1u, 0u, 0u, 0u, 0u);
    uint32_t checkins;

    TEST_ASSERT_EQUAL_INT(CAN_INV_OK, can_inv_init(&cfg, true));
    wp4_stub_set_safety_state(SAFETY_STATE_LV_ON);
    can_inv_on_rx(&f, 0u);
    can_inv_cycle(0u);
    TEST_ASSERT_FALSE(drv_fdcan_init_mode());
    checkins = wp4_stub_checkin_count();
    TEST_ASSERT_TRUE(checkins > 0u);

    b.bitrate_bps = CAN_INV_RATE_250K;
    b.fd_enable = false;
    wp4_stub_set_safety_state(SAFETY_STATE_STANDBY_LV_OFF);
    can_inv_cycle(10u);
    TEST_ASSERT_EQUAL_INT(CAN_INV_OK, can_inv_set_bus_config(&b, true));
    fdcan_host_init_stuck(0u, true);
    can_inv_cycle(20u);
    fdcan_host_init_stuck(0u, false);
    TEST_ASSERT_TRUE(drv_fdcan_hw_faulted());
    /* The stuck peripheral ignored the INIT = 1 attempt; TX gating and the WP1
     * shutdown hook are the barriers. */
    TEST_ASSERT_FALSE(drv_fdcan_init_mode());
    TEST_ASSERT_EQUAL_UINT32(1u, wp4_stub_shutdown_count());
    TEST_ASSERT_EQUAL_UINT32(1u, wp4_stub_disable_request_count());
    checkins = wp4_stub_checkin_count();

    wp4_stub_set_safety_state(SAFETY_STATE_LV_ON);
    (void)can_inv_request_disable();
    can_inv_cycle(30u);
    can_inv_cycle(40u);
    TEST_ASSERT_EQUAL_UINT32(0u, fdcan_host_tx_log_count());
    fdcan_host_set_init_bit(false);
    (void)can_inv_request_disable();
    can_inv_cycle(50u);
    TEST_ASSERT_EQUAL_UINT32(0u, fdcan_host_tx_log_count());
    TEST_ASSERT_EQUAL_UINT32(checkins, wp4_stub_checkin_count());
    TEST_ASSERT_EQUAL_UINT32(1u, wp4_stub_disable_request_count());
    TEST_ASSERT_EQUAL_UINT32(1u, wp4_stub_shutdown_count());
    assert_all_apis_not_configured();

    /* Driver level: later reconfigure/hw_init refused, no second shutdown. */
    {
        can_inv_bit_timing_t t;
        TEST_ASSERT_TRUE(can_inv_bit_timing_lookup(500000u, &t));
        TEST_ASSERT_EQUAL_INT(DRV_FDCAN_ERR_HW_TIMEOUT, drv_fdcan_reconfigure(&t, false));
        TEST_ASSERT_EQUAL_INT(DRV_FDCAN_ERR_HW_TIMEOUT, drv_fdcan_hw_init(&t, false));
        TEST_ASSERT_EQUAL_INT(DRV_FDCAN_ERR_HW_TIMEOUT, drv_fdcan_reconfigure(NULL, false)); /* latched fault checked first */
    }
    TEST_ASSERT_EQUAL_UINT32(1u, wp4_stub_shutdown_count());
}

/* Leaving INIT never completes during a runtime reconfigure. */
static void test_reconfigure_timeout_leave_init(void)
{
    can_inv_bit_timing_t t;

    TEST_ASSERT_TRUE(can_inv_bit_timing_lookup(500000u, &t));
    TEST_ASSERT_EQUAL_INT(DRV_FDCAN_OK, drv_fdcan_hw_init(&t, false));
    /* Enter INIT succeeds, leaving INIT never completes: stuck only after entry.
     * The host model freezes INIT at its current value while "never" is set, so
     * drive entry first, then freeze. */
    fdcan_host_set_init_bit(true);
    fdcan_host_init_stuck(0u, true);
    TEST_ASSERT_EQUAL_INT(DRV_FDCAN_ERR_HW_TIMEOUT, drv_fdcan_reconfigure(&t, false));
    TEST_ASSERT_TRUE(drv_fdcan_hw_faulted());
    TEST_ASSERT_TRUE(drv_fdcan_init_mode());
    TEST_ASSERT_EQUAL_UINT32(1u, wp4_stub_shutdown_count());
    drv_fdcan_set_tx_allowed(true);
    fdcan_host_set_init_bit(false);
    {
        can_inv_frame_t f;
        TEST_ASSERT_TRUE(can_inv_codec_encode_disable(&f));
        TEST_ASSERT_EQUAL_INT(DRV_FDCAN_ERR_TX_BLOCKED, drv_fdcan_send(&f));
    }
    TEST_ASSERT_EQUAL_UINT32(0u, fdcan_host_tx_log_count());
}

/* Arch v1.5 section 14: bus monitoring (CCCR.MON) until configured.
 * Missing or invalid flash config: MON stays set across cycles.
 * Valid flash config: MON is cleared inside drv_fdcan_hw_init, before any cycle.
 * Missing config later made valid by set_bus_config: MON clears only when the
 * cycle applies drv_fdcan_reconfigure. */
static void test_init_bus_monitoring_until_configured(void)
{
    bsp_flash_cfg_block_t cfg = make_cfg(500000u, 0u);
    can_inv_bus_cfg_t b;

    b.bitrate_bps = CAN_INV_RATE_250K;
    b.fd_enable = false;

    TEST_ASSERT_EQUAL_INT(CAN_INV_ERR_NOT_CONFIGURED, can_inv_init(NULL, true));
    TEST_ASSERT_TRUE(drv_fdcan_monitoring_mode());
    can_inv_cycle(10u);
    can_inv_cycle(20u);
    TEST_ASSERT_TRUE(drv_fdcan_monitoring_mode());

    TEST_ASSERT_EQUAL_INT(CAN_INV_ERR_NOT_CONFIGURED, can_inv_init(&cfg, false));
    TEST_ASSERT_TRUE(drv_fdcan_monitoring_mode());
    can_inv_cycle(30u);
    can_inv_cycle(40u);
    TEST_ASSERT_TRUE(drv_fdcan_monitoring_mode());

    /* Valid flash config clears MON in hw_init, before any cycle or reconfigure. */
    TEST_ASSERT_EQUAL_INT(CAN_INV_OK, can_inv_init(&cfg, true));
    TEST_ASSERT_FALSE(drv_fdcan_monitoring_mode());
    can_inv_cycle(50u);
    TEST_ASSERT_FALSE(drv_fdcan_monitoring_mode());

    /* Start unconfigured, then apply a valid bus config. MON stays set until
     * the cycle runs reconfigure, and is clear afterwards. */
    wp4_stub_reset();
    TEST_ASSERT_EQUAL_INT(CAN_INV_ERR_NOT_CONFIGURED, can_inv_init(NULL, false));
    TEST_ASSERT_TRUE(drv_fdcan_monitoring_mode());
    wp4_stub_set_safety_state(SAFETY_STATE_SAFE_OFF);
    TEST_ASSERT_EQUAL_INT(CAN_INV_OK, can_inv_set_bus_config(&b, true));
    TEST_ASSERT_TRUE(drv_fdcan_monitoring_mode());
    can_inv_cycle(60u);
    TEST_ASSERT_FALSE(drv_fdcan_monitoring_mode());
}

/* M-477: observe the core TX decision itself, not the driver barrier.
 * Counts calls of drv_fdcan_set_tx_allowed(true) as requested, and every
 * drv_fdcan_send() entry, including submits the driver blocks. */
static void assert_core_tx_not_rearmed(void)
{
    TEST_ASSERT_EQUAL_UINT32(0u, drv_fdcan_test_tx_allow_true_calls());
    TEST_ASSERT_EQUAL_UINT32(0u, drv_fdcan_test_send_calls());
}

static void test_core_tx_decision_after_latched_fault(void)
{
    bsp_flash_cfg_block_t cfg = make_cfg(500000u, 0u);
    can_inv_bus_cfg_t b;
    can_inv_frame_t f = make_state_frame(1u, 0u, 0u, 0u, 0u);

    b.bitrate_bps = CAN_INV_RATE_250K;
    b.fd_enable = false;

    /* Leaving INIT during can_inv_init. */
    fdcan_host_init_stuck(0u, true);
    TEST_ASSERT_EQUAL_INT(CAN_INV_ERR_NOT_CONFIGURED, can_inv_init(&cfg, true));
    fdcan_host_init_stuck(0u, false);
    TEST_ASSERT_TRUE(drv_fdcan_hw_faulted());

    wp4_stub_set_safety_state(SAFETY_STATE_LV_ON);
    can_inv_on_rx(&f, 0u);
    fdcan_host_set_init_bit(false);
    (void)can_inv_request_disable();
    drv_fdcan_test_reset_tx_observe();
    TEST_ASSERT_EQUAL_INT(CAN_INV_ERR_NOT_CONFIGURED, can_inv_request_disable());
    can_inv_cycle(10u);
    TEST_ASSERT_EQUAL_UINT32(0u, drv_fdcan_test_send_calls());
    can_inv_cycle(20u);
    TEST_ASSERT_FALSE(drv_fdcan_init_mode());
    assert_core_tx_not_rearmed();
    TEST_ASSERT_EQUAL_UINT32(0u, fdcan_host_tx_log_count());

    /* Entering INIT during a bus-config reconfigure while running.
     * Queue a Disable while TX is still blocked so the request stays pending,
     * then latch the fault. After the fault the contract API refuses a new
     * Disable, so the pending submit is the core TX attempt that remains. */
    wp4_stub_reset();
    TEST_ASSERT_EQUAL_INT(CAN_INV_OK, can_inv_init(&cfg, true));
    wp4_stub_set_safety_state(SAFETY_STATE_SAFE_OFF);
    can_inv_cycle(0u);
    TEST_ASSERT_EQUAL_INT(CAN_INV_OK, can_inv_request_disable());
    can_inv_cycle(10u);
    TEST_ASSERT_EQUAL_UINT32(0u, fdcan_host_tx_log_count());

    TEST_ASSERT_EQUAL_INT(CAN_INV_OK, can_inv_set_bus_config(&b, true));
    fdcan_host_init_stuck(0u, true);
    can_inv_cycle(20u);
    fdcan_host_init_stuck(0u, false);
    TEST_ASSERT_TRUE(drv_fdcan_hw_faulted());

    wp4_stub_set_safety_state(SAFETY_STATE_LV_ON);
    fdcan_host_set_init_bit(false);
    (void)can_inv_request_disable();
    drv_fdcan_test_reset_tx_observe();
    can_inv_cycle(30u);
    can_inv_cycle(40u);
    TEST_ASSERT_FALSE(drv_fdcan_init_mode());
    assert_core_tx_not_rearmed();
    TEST_ASSERT_EQUAL_UINT32(0u, fdcan_host_tx_log_count());
}

/* WP4-08: runtime reconfigure writes no RCC, NVIC or CCU register. */
static void test_reconfigure_touches_no_privileged_registers(void)
{
    bsp_flash_cfg_block_t cfg = make_cfg(500000u, 0u);
    can_inv_bus_cfg_t b;
    can_inv_bit_timing_t t;
    uint32_t rcc;
    uint32_t nvic;
    uint32_t ccu;

    TEST_ASSERT_EQUAL_INT(CAN_INV_OK, can_inv_init(&cfg, true));
    TEST_ASSERT_TRUE(fdcan_host_rcc_write_count() > 0u);
    TEST_ASSERT_TRUE(fdcan_host_nvic_write_count() > 0u);
    TEST_ASSERT_TRUE(fdcan_host_ccu_write_count() > 0u);
    rcc = fdcan_host_rcc_write_count();
    nvic = fdcan_host_nvic_write_count();
    ccu = fdcan_host_ccu_write_count();

    b.bitrate_bps = CAN_INV_RATE_250K;
    b.fd_enable = false;
    wp4_stub_set_safety_state(SAFETY_STATE_SAFE_OFF);
    TEST_ASSERT_EQUAL_INT(CAN_INV_OK, can_inv_set_bus_config(&b, true));
    can_inv_cycle(10u);
    TEST_ASSERT_EQUAL_HEX32(0x00130C01u, fdcan_host_reg(0x4000A000u + 0x1Cu)); /* NBTP 250k */
    TEST_ASSERT_FALSE(drv_fdcan_monitoring_mode());

    TEST_ASSERT_TRUE(can_inv_bit_timing_lookup(1000000u, &t));
    TEST_ASSERT_EQUAL_INT(DRV_FDCAN_OK, drv_fdcan_reconfigure(&t, true));
    TEST_ASSERT_TRUE(drv_fdcan_monitoring_mode());
    TEST_ASSERT_EQUAL_INT(DRV_FDCAN_OK, drv_fdcan_reconfigure(&t, false));
    TEST_ASSERT_FALSE(drv_fdcan_monitoring_mode());
    TEST_ASSERT_EQUAL_INT(DRV_FDCAN_ERR_PARAM, drv_fdcan_reconfigure(NULL, false));

    TEST_ASSERT_EQUAL_UINT32(rcc, fdcan_host_rcc_write_count());
    TEST_ASSERT_EQUAL_UINT32(nvic, fdcan_host_nvic_write_count());
    TEST_ASSERT_EQUAL_UINT32(ccu, fdcan_host_ccu_write_count());
    TEST_ASSERT_EQUAL_UINT32(0u, wp4_stub_shutdown_count());
}

/* WP4-07: Clear Faults needs safety_ctrl unlocked at request and before TX. */
static void test_clear_faults_requires_unlocked(void)
{
    bsp_flash_cfg_block_t cfg = make_cfg(500000u, 0u);
    can_inv_frame_t f = make_state_frame(3u, 1u, 0u, 0u, 0u);

    TEST_ASSERT_EQUAL_INT(CAN_INV_OK, can_inv_init(&cfg, true));
    can_inv_on_rx(&f, 0u);
    wp4_stub_set_safety_state(SAFETY_STATE_LV_ON);
    can_inv_cycle(5u);

    /* Locked: request refused. */
    wp4_stub_set_unlocked(false);
    TEST_ASSERT_EQUAL_INT(CAN_INV_ERR_WRONG_STATE, can_inv_request_clear_faults());
    can_inv_cycle(10u);
    TEST_ASSERT_EQUAL_UINT32(0u, fdcan_host_tx_log_id_count(0x019u));

    /* Accepted while unlocked, locked before the cycle: dropped, not sent. */
    wp4_stub_set_unlocked(true);
    TEST_ASSERT_EQUAL_INT(CAN_INV_OK, can_inv_request_clear_faults());
    wp4_stub_set_unlocked(false);
    can_inv_cycle(20u);
    TEST_ASSERT_EQUAL_UINT32(0u, fdcan_host_tx_log_id_count(0x019u));

    /* Unlocked again: not retried. */
    wp4_stub_set_unlocked(true);
    can_inv_cycle(30u);
    TEST_ASSERT_EQUAL_UINT32(0u, fdcan_host_tx_log_id_count(0x019u));

    /* Unlocked, LV_ON, fresh, Faulted: sent once. */
    TEST_ASSERT_EQUAL_INT(CAN_INV_OK, can_inv_request_clear_faults());
    can_inv_cycle(40u);
    TEST_ASSERT_EQUAL_UINT32(1u, fdcan_host_tx_log_id_count(0x019u));
}

/* WP4-09: seqlock reader gives up after the retry bound. */
static void test_seqlock_retry_bound(void)
{
    bsp_flash_cfg_block_t cfg = make_cfg(500000u, 0u);
    can_inv_snapshot_t s;
    can_inv_frame_t f = make_state_frame(1u, 0u, 0u, 0u, 0u);
    int32_t v = 0;

    TEST_ASSERT_EQUAL_INT(CAN_INV_OK, can_inv_init(&cfg, true));
    wp4_stub_set_safety_state(SAFETY_STATE_LV_ON);
    can_inv_on_rx(&f, 0u);
    can_inv_cycle(5u);

    can_inv_test_seqlock_disturb(3u);
    TEST_ASSERT_EQUAL_INT(CAN_INV_ERR_WRONG_STATE, can_inv_get_snapshot(&s));
    TEST_ASSERT_FALSE(s.telemetry_present);
    TEST_ASSERT_EQUAL_INT(CAN_INV_STATE_UNKNOWN, s.inv_state);

    /* Telemetry treated as not fresh: EEPROM get refused. */
    can_inv_test_seqlock_disturb(3u);
    TEST_ASSERT_EQUAL_INT(CAN_INV_ERR_NOT_CONFIGURED, can_inv_eeprom_get(1u, &v, 10u));
    can_inv_test_seqlock_disturb(0u);

    TEST_ASSERT_EQUAL_INT(CAN_INV_OK, can_inv_get_snapshot(&s));
    TEST_ASSERT_TRUE(s.telemetry_present);

    /* One disturbed read still succeeds within the bound. */
    can_inv_test_seqlock_disturb(1u);
    TEST_ASSERT_EQUAL_INT(CAN_INV_OK, can_inv_get_snapshot(&s));
}


/* Branch closure for the latched-fault paths. */
static void test_hw_fault_branch_closure(void)
{
    bsp_flash_cfg_block_t cfg = make_cfg(500000u, 0u);
    can_inv_bus_cfg_t b;
    can_inv_bit_timing_t t;
    int32_t v = 0;

    b.bitrate_bps = CAN_INV_RATE_250K;
    b.fd_enable = false;
    TEST_ASSERT_TRUE(can_inv_bit_timing_lookup(500000u, &t));

    /* Driver fault latched outside can_inv: can_inv_init adopts it. */
    fdcan_host_init_stuck(0u, true);
    TEST_ASSERT_EQUAL_INT(DRV_FDCAN_ERR_HW_TIMEOUT, drv_fdcan_hw_init(&t, false));
    fdcan_host_init_stuck(0u, false);
    TEST_ASSERT_EQUAL_INT(CAN_INV_ERR_NOT_CONFIGURED, can_inv_init(&cfg, true));
    TEST_ASSERT_EQUAL_UINT32(1u, wp4_stub_disable_request_count());

    /* Bus-config request queued, then fault latched before the cycle applies it. */
    wp4_stub_reset();
    TEST_ASSERT_EQUAL_INT(CAN_INV_OK, can_inv_init(&cfg, true));
    wp4_stub_set_safety_state(SAFETY_STATE_SAFE_OFF);
    TEST_ASSERT_EQUAL_INT(CAN_INV_OK, can_inv_set_bus_config(&b, true));
    fdcan_host_init_stuck(0u, true);
    TEST_ASSERT_EQUAL_INT(DRV_FDCAN_ERR_HW_TIMEOUT, drv_fdcan_reconfigure(&t, false));
    fdcan_host_init_stuck(0u, false);
    can_inv_cycle(10u); /* core not yet latched? driver is: step still runs reconfigure */

    /* EEPROM get while the core fault is latched. */
    TEST_ASSERT_EQUAL_INT(CAN_INV_ERR_NOT_CONFIGURED, can_inv_init(&cfg, true));
    TEST_ASSERT_EQUAL_INT(CAN_INV_ERR_NOT_CONFIGURED, can_inv_eeprom_get(1u, &v, 10u));

    /* Bus-off recovery while latched leaves INIT set. */
    fdcan_host_set_bus_off(true);
    fdcan_host_set_init_bit(true);
    drv_fdcan_start_bus_off_recovery();
    TEST_ASSERT_TRUE(drv_fdcan_init_mode());
    can_inv_cycle(20u);
    TEST_ASSERT_TRUE(drv_fdcan_init_mode());
}


/* inverter_if hooks treat a failed snapshot read as telemetry not present. */
static void test_inverter_if_snapshot_read_failure(void)
{
    bsp_flash_cfg_block_t cfg = make_cfg(500000u, 0u);
    can_inv_frame_t f = make_state_frame(1u, 0u, 0u, 0u, 0u);

    TEST_ASSERT_EQUAL_INT(CAN_INV_OK, can_inv_init(&cfg, true));
    wp4_stub_set_safety_state(SAFETY_STATE_LV_ON);
    can_inv_on_rx(&f, 0u);
    can_inv_cycle(5u);
    TEST_ASSERT_TRUE(inverter_if_telemetry_present());
    TEST_ASSERT_TRUE(inverter_if_is_disabled_state());

    can_inv_test_seqlock_disturb(3u);
    TEST_ASSERT_FALSE(inverter_if_telemetry_present());
    can_inv_test_seqlock_disturb(3u);
    TEST_ASSERT_FALSE(inverter_if_is_disabled_state());
    can_inv_test_seqlock_disturb(3u);
    TEST_ASSERT_FALSE(inverter_if_fault_active());
    can_inv_test_seqlock_disturb(0u);
    TEST_ASSERT_TRUE(inverter_if_telemetry_present());

    /* Latched INIT timeout: snapshot refused. */
    fdcan_host_init_stuck(0u, true);
    TEST_ASSERT_EQUAL_INT(CAN_INV_ERR_NOT_CONFIGURED, can_inv_init(&cfg, true));
    fdcan_host_init_stuck(0u, false);
    TEST_ASSERT_FALSE(inverter_if_telemetry_present());
    TEST_ASSERT_FALSE(inverter_if_is_disabled_state());
    TEST_ASSERT_FALSE(inverter_if_fault_active());
    TEST_ASSERT_FALSE(inverter_if_send_disable());
}

/* ---------------- Bounded-loop rule (Lead systemic ruling) ----------------
 * Each bounded wait/poll/retry loop gets: success when the condition arrives on
 * the last allowed iteration, and a never-arrives case that terminates with the
 * documented failure. Iteration counts are pinned to literals so LIMIT+/-1 and
 * '<' -> '<=' mutants are caught. */

static uint32_t s_bl_delay_calls;
static uint32_t s_bl_respond_at; /* delay-hook call on which the EEPROM response is injected; 0 = never */

static void bl_eeprom_hook(void)
{
    s_bl_delay_calls++;
    can_inv_cycle(s_bl_delay_calls * 10u);
    if ((s_bl_respond_at != 0u) && (s_bl_delay_calls == s_bl_respond_at) &&
        (fdcan_host_tx_log_id_count(CAN_INV_ID_EEPROM_GET_TX) != 0u)) {
        can_inv_frame_t r;
        (void)memset(&r, 0, sizeof(r));
        r.id = CAN_INV_ID_EEPROM_GET_RSP_RX;
        r.dlc = 8u;
        fdcan_host_rx_push(&r);
        can_inv_rx_isr();
    }
}

/* drv_fdcan.c wait_init(): while ((!done) && (polls < INIT_POLL_LIMIT)), INIT_POLL_LIMIT 100000.
 * Failure: DRV_FDCAN_ERR_HW_TIMEOUT and the fault latches (drv_fdcan.h). */
static void test_bounded_init_poll_leave_limit_minus_one(void)
{
    can_inv_bit_timing_t t;

    TEST_ASSERT_TRUE(can_inv_bit_timing_lookup(500000u, &t));
    /* Leaving INIT during drv_fdcan_hw_init(): INIT clears on the 100000th poll. */
    fdcan_host_reset();
    fdcan_host_init_stuck(100005u, false);
    TEST_ASSERT_EQUAL_INT(DRV_FDCAN_OK, drv_fdcan_hw_init(&t, false));
    TEST_ASSERT_FALSE(drv_fdcan_hw_faulted());
    TEST_ASSERT_EQUAL_UINT32(100005u, fdcan_host_cccr_read_count()); /* before init_mode(): it reads CCCR */
    TEST_ASSERT_FALSE(drv_fdcan_init_mode());
}

static void test_bounded_init_poll_enter_limit_minus_one(void)
{
    can_inv_bit_timing_t t;

    TEST_ASSERT_TRUE(can_inv_bit_timing_lookup(500000u, &t));
    TEST_ASSERT_EQUAL_INT(DRV_FDCAN_OK, drv_fdcan_hw_init(&t, false));
    /* Entering INIT during drv_fdcan_reconfigure(): INIT sets on the 100000th poll. */
    fdcan_host_init_stuck(100001u, false);
    TEST_ASSERT_EQUAL_INT(DRV_FDCAN_OK, drv_fdcan_reconfigure(&t, false));
    TEST_ASSERT_FALSE(drv_fdcan_hw_faulted());
    TEST_ASSERT_FALSE(drv_fdcan_init_mode());
}

static void test_bounded_init_poll_never_follows(void)
{
    can_inv_bit_timing_t t;
    uint32_t before;

    TEST_ASSERT_TRUE(can_inv_bit_timing_lookup(500000u, &t));
    /* Leave INIT never completes: exactly 100000 polls, then HW_TIMEOUT latched. */
    fdcan_host_reset();
    fdcan_host_init_stuck(0u, true);
    TEST_ASSERT_EQUAL_INT(DRV_FDCAN_ERR_HW_TIMEOUT, drv_fdcan_hw_init(&t, false));
    TEST_ASSERT_TRUE(drv_fdcan_hw_faulted());
    TEST_ASSERT_EQUAL_UINT32(100006u, fdcan_host_cccr_read_count());

    /* Enter INIT never completes during reconfigure: exactly 100000 polls. */
    fdcan_host_reset();
    drv_fdcan_test_reset_hw_fault();
    TEST_ASSERT_EQUAL_INT(DRV_FDCAN_OK, drv_fdcan_hw_init(&t, false));
    before = fdcan_host_cccr_read_count();
    fdcan_host_init_stuck(0u, true);
    TEST_ASSERT_EQUAL_INT(DRV_FDCAN_ERR_HW_TIMEOUT, drv_fdcan_reconfigure(&t, false));
    fdcan_host_init_stuck(0u, false);
    TEST_ASSERT_TRUE(drv_fdcan_hw_faulted());
    TEST_ASSERT_EQUAL_UINT32(100002u, fdcan_host_cccr_read_count() - before);
}

/* can_inv_core.c core_read_published(): do ... while ((!consistent) && (tries < 8)).
 * Exhaustion returns false; can_inv_get_snapshot() maps it to CAN_INV_ERR_WRONG_STATE
 * with telemetry reported not fresh (WP4-09). */
static void test_bounded_seqlock_limit_minus_one_success(void)
{
    bsp_flash_cfg_block_t cfg = make_cfg(500000u, 0u);
    can_inv_snapshot_t s;

    TEST_ASSERT_EQUAL_INT(CAN_INV_OK, can_inv_init(&cfg, true));
    can_inv_test_seqlock_tear_left(7u);
    can_inv_test_seqlock_tries_clear();
    TEST_ASSERT_EQUAL_INT(CAN_INV_OK, can_inv_get_snapshot(&s));
    TEST_ASSERT_EQUAL_UINT32(8u, can_inv_test_seqlock_tries());
    TEST_ASSERT_TRUE(s.configured);
}

static void test_bounded_seqlock_never_consistent(void)
{
    bsp_flash_cfg_block_t cfg = make_cfg(500000u, 0u);
    can_inv_snapshot_t s;

    TEST_ASSERT_EQUAL_INT(CAN_INV_OK, can_inv_init(&cfg, true));
    can_inv_test_seqlock_disturb(3u);
    can_inv_test_seqlock_tries_clear();
    TEST_ASSERT_EQUAL_INT(CAN_INV_ERR_WRONG_STATE, can_inv_get_snapshot(&s));
    can_inv_test_seqlock_disturb(0u);
    TEST_ASSERT_EQUAL_UINT32(8u, can_inv_test_seqlock_tries());
    TEST_ASSERT_FALSE(s.telemetry_present);
    TEST_ASSERT_EQUAL_INT(CAN_INV_STATE_UNKNOWN, s.inv_state);
}

/* can_inv_core.c can_inv_eeprom_get(): while ((done != seq) && (elapsed < timeout_ms)).
 * No response: CAN_INV_ERR_TIMEOUT (design_note KC-04 / CD-14). The response is
 * handled by can_inv_cycle(), which the delay hook runs after injecting, so the
 * last response that can still be accepted is injected on delay call timeout_ms - 1. */
static void test_bounded_eeprom_wait_limit_minus_one_success(void)
{
    int32_t v = 0;

    phase_b_ready();
    s_bl_delay_calls = 0u;
    s_bl_respond_at = 19u;
    wp4_stub_set_delay_hook(bl_eeprom_hook);
    TEST_ASSERT_EQUAL_INT(CAN_INV_ERR_UNSUPPORTED, can_inv_eeprom_get(5u, &v, 20u));
    wp4_stub_set_delay_hook(NULL);
    TEST_ASSERT_EQUAL_UINT32(20u, s_bl_delay_calls);
}

static void test_bounded_eeprom_wait_never_arrives(void)
{
    int32_t v = 0;

    phase_b_ready();
    s_bl_delay_calls = 0u;
    s_bl_respond_at = 0u;
    wp4_stub_set_delay_hook(bl_eeprom_hook);
    TEST_ASSERT_EQUAL_INT(CAN_INV_ERR_TIMEOUT, can_inv_eeprom_get(5u, &v, 20u));
    wp4_stub_set_delay_hook(NULL);
    TEST_ASSERT_EQUAL_UINT32(20u, s_bl_delay_calls);
}


/* codec.c codec_data_zero_from(): for (i = first; i < CAN_INV_DLC_CMD; i++), first = 1.
 * Bytes 1..4 must be zero. data[4] is the last checked byte; data[5] is past the bound. */
static void test_codec_zero_check_last_byte(void)
{
    can_inv_frame_t f;

    TEST_ASSERT_TRUE(can_inv_codec_encode_disable(&f));
    TEST_ASSERT_TRUE(can_inv_codec_tx_allowed(&f));
    f.data[4] = 1u;
    TEST_ASSERT_FALSE(can_inv_codec_tx_allowed(&f));

    TEST_ASSERT_TRUE(can_inv_codec_encode_clear_faults(CAN_INV_STATE_FAULTED, &f));
    TEST_ASSERT_TRUE(can_inv_codec_tx_allowed(&f));
    f.data[5] = 1u;
    TEST_ASSERT_TRUE(can_inv_codec_tx_allowed(&f));
}

/* 0x01D: accept DLC 8 only. DLC 0..7 and 9..15 are malformed. */
static void test_eeprom_get_rsp_dlc(void)
{
    can_inv_frame_t f;
    uint32_t dlc;

    (void)memset(&f, 0, sizeof(f));
    f.id = CAN_INV_ID_EEPROM_GET_RSP_RX;
    f.dlc = 8u;
    TEST_ASSERT_EQUAL_INT(CAN_INV_RX_EEPROM_GET_RSP, can_inv_codec_decode_rx(&f, NULL));
    for (dlc = 0u; dlc <= 15u; dlc++) {
        if (dlc != 8u) {
            f.dlc = (uint8_t)dlc;
            TEST_ASSERT_EQUAL_INT(CAN_INV_RX_MALFORMED, can_inv_codec_decode_rx(&f, NULL));
        }
    }
}

/* bit_timing table has 4 entries; the last is 1000000. A bitrate that is not in the
 * table, including 0, must not match a read past the table. */
static void test_bit_timing_last_entry_and_past_table(void)
{
    can_inv_bit_timing_t t;

    TEST_ASSERT_TRUE(can_inv_bit_timing_lookup(1000000u, &t));
    TEST_ASSERT_EQUAL_UINT32(1000000u, t.bitrate_bps);
    TEST_ASSERT_EQUAL_UINT16(4u, t.nbrp);
    TEST_ASSERT_FALSE(can_inv_bit_timing_lookup(0u, &t));
    /* Guard bitrate stored immediately after the last table entry. A bound+1
     * or <= mutant of the lookup loop reads it and reports a match. */
    TEST_ASSERT_FALSE(can_inv_bit_timing_lookup(0xA5A5A5A5u, &t));
}

/* drv_fdcan_rx_pop() zeroes data[0..7] before copying the payload, and then sets
 * extended/remote/fd from the element. A classic frame must keep those flags. */
static void test_rx_pop_payload_and_flags(void)
{
    can_inv_bit_timing_t t;
    can_inv_frame_t f;
    can_inv_frame_t r;

    TEST_ASSERT_TRUE(can_inv_bit_timing_lookup(500000u, &t));
    TEST_ASSERT_EQUAL_INT(DRV_FDCAN_OK, drv_fdcan_hw_init(&t, false));
    f = make_state_frame(2u, 0x11u, 0x22u, 0x33u, 0x44u);
    f.extended = false;
    f.remote = false;
    f.fd = false;
    fdcan_host_rx_push(&f);
    (void)memset(&r, 0xA5, sizeof(r));
    TEST_ASSERT_TRUE(drv_fdcan_rx_pop(&r));
    TEST_ASSERT_FALSE(r.extended);
    TEST_ASSERT_FALSE(r.remote);
    TEST_ASSERT_FALSE(r.fd);
    TEST_ASSERT_EQUAL_UINT8(8u, r.dlc);
    TEST_ASSERT_EQUAL_UINT8(2u, r.data[0]);
    TEST_ASSERT_EQUAL_UINT8(0x44u, r.data[7]);
}

/* One RX ISR drains a full hardware FIFO of 16, and one cycle drains a full queue of 16. */
static void test_drain_exactly_16_frames(void)
{
    can_inv_snapshot_t s;
    can_inv_frame_t f;
    uint32_t i;

    phase_b_ready();
    f = make_state_frame(3u, 0x01u, 0x00u, 0u, 0u);
    for (i = 0u; i < 16u; i++) {
        fdcan_host_rx_push(&f);
    }
    can_inv_rx_isr();
    can_inv_cycle(10u);
    TEST_ASSERT_EQUAL_INT(CAN_INV_OK, can_inv_get_snapshot(&s));
    TEST_ASSERT_EQUAL_UINT32(17u, s.rx_frame_count); /* phase_b_ready already counted one state frame */
    TEST_ASSERT_EQUAL_UINT32(0u, can_inv_rx_queue_drops());
}


static can_inv_frame_t s_mid_frame;

static void mid_drain_push_fifo(void)
{
    fdcan_host_rx_push(&s_mid_frame);
}

static void mid_drain_enqueue_via_isr(void)
{
    fdcan_host_rx_push(&s_mid_frame);
    can_inv_rx_isr();
}

/* ISR drain, core.c:514. After the first acknowledge frees a FIFO slot, a 17th
 * frame is pushed. One ISR call must consume exactly 16 and leave the 17th in
 * the FIFO. bound+1 and <= take that frame in the same call. */
static void test_isr_drain_leaves_17th_pending(void)
{
    can_inv_snapshot_t s;
    can_inv_frame_t f;
    uint32_t i;

    phase_b_ready();
    f = make_state_frame(3u, 0x01u, 0x00u, 0u, 0u);
    s_mid_frame = f;
    for (i = 0u; i < 16u; i++) {
        fdcan_host_rx_push(&f);
    }
    fdcan_host_set_rx_ack_hook(mid_drain_push_fifo, 1u);
    can_inv_rx_isr();
    fdcan_host_set_rx_ack_hook(NULL, 0u);
    TEST_ASSERT_EQUAL_UINT32(1u, fdcan_host_rx_fill());
    TEST_ASSERT_EQUAL_UINT32(0u, can_inv_rx_queue_drops());
    can_inv_cycle(10u);
    TEST_ASSERT_EQUAL_INT(CAN_INV_OK, can_inv_get_snapshot(&s));
    TEST_ASSERT_EQUAL_UINT32(17u, s.rx_frame_count);
    can_inv_rx_isr();
    TEST_ASSERT_EQUAL_UINT32(0u, fdcan_host_rx_fill());
    can_inv_cycle(20u);
    TEST_ASSERT_EQUAL_INT(CAN_INV_OK, can_inv_get_snapshot(&s));
    TEST_ASSERT_EQUAL_UINT32(18u, s.rx_frame_count);
}

/* Cycle drain, core.c:545. After the first receive frees a queue slot, the ISR
 * enqueues a 17th frame. One cycle must consume exactly 16 and leave the 17th
 * queued. bound+1 and <= consume it in the same cycle. */
static void test_cycle_drain_leaves_17th_pending(void)
{
    can_inv_snapshot_t s;
    can_inv_frame_t f;
    uint32_t i;

    phase_b_ready();
    f = make_state_frame(3u, 0x01u, 0x00u, 0u, 0u);
    s_mid_frame = f;
    for (i = 0u; i < 16u; i++) {
        fdcan_host_rx_push(&f);
    }
    can_inv_rx_isr();
    TEST_ASSERT_EQUAL_UINT32(16u, wp4_stub_queue_count());
    wp4_stub_set_queue_recv_hook(mid_drain_enqueue_via_isr, 1u);
    can_inv_cycle(10u);
    wp4_stub_set_queue_recv_hook(NULL, 0u);
    TEST_ASSERT_EQUAL_UINT32(1u, wp4_stub_queue_count());
    TEST_ASSERT_EQUAL_INT(CAN_INV_OK, can_inv_get_snapshot(&s));
    TEST_ASSERT_EQUAL_UINT32(17u, s.rx_frame_count);
    can_inv_cycle(20u);
    TEST_ASSERT_EQUAL_UINT32(0u, wp4_stub_queue_count());
    TEST_ASSERT_EQUAL_INT(CAN_INV_OK, can_inv_get_snapshot(&s));
    TEST_ASSERT_EQUAL_UINT32(18u, s.rx_frame_count);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_timing_table_values);
    RUN_TEST(test_timing_rejects);
    RUN_TEST(test_codec_state_mapping_all);
    RUN_TEST(test_codec_decode_016_endianness);
    RUN_TEST(test_codec_decode_classification);
    RUN_TEST(test_codec_encode_disable_and_clear);
    RUN_TEST(test_codec_tx_guard_rejects_motion_and_eeprom_set);
    RUN_TEST(test_bus_silent_truth_table);
    RUN_TEST(test_init_unconfigured_is_bus_silent);
    RUN_TEST(test_pd2_follows_polled_lv_state);
    RUN_TEST(test_supervision_checkin_each_cycle);
    RUN_TEST(test_disable_only_when_tx_allowed);
    RUN_TEST(test_clear_faults_gated_to_faulted);
    RUN_TEST(test_eeprom_set_never_transmits_01a);
    RUN_TEST(test_eeprom_get_timeout_bounds);
    RUN_TEST(test_set_bus_config_gating);
    RUN_TEST(test_inverter_if_disabled_false_on_telemetry_loss);
    RUN_TEST(test_driver_rejects);
    RUN_TEST(test_phase_a_branch_closure);
    RUN_TEST(test_supervision_handle_binding);
    RUN_TEST(test_supervision_unbound_and_rejected);
    RUN_TEST(test_bind_distinct_rejections);
    RUN_TEST(test_eeprom_get_bus_off_and_state_change);
    RUN_TEST(test_phase_b_branch_closure);
    RUN_TEST(test_eeprom_get_exchange);
    RUN_TEST(test_stale_disable_retries_when_tx_blocked);
    RUN_TEST(test_stale_upstream_requests_disable);
    RUN_TEST(test_bus_off_recovery);
    RUN_TEST(test_rx_isr_queue_to_cycle);
    RUN_TEST(test_driver_tx_fifo_full_and_rx_pop);
    RUN_TEST(test_driver_init_timeout);
    RUN_TEST(test_driver_register_init);
    RUN_TEST(test_bus_config_cross_checks_polled_state);
    RUN_TEST(test_tx_id_counter_counts_per_id);
    RUN_TEST(test_bus_config_queued_and_rechecked);
    RUN_TEST(test_snapshot_seqlock_consistent);
    RUN_TEST(test_disabled_state_only_ready_to_switch_fresh);
    RUN_TEST(test_clear_faults_policy);
    RUN_TEST(test_review_branch_closure);
    RUN_TEST(test_init_timeout_leave_init_fail_safe);
    RUN_TEST(test_reconfigure_timeout_enter_init_fail_safe);
    RUN_TEST(test_reconfigure_timeout_leave_init);
    RUN_TEST(test_init_bus_monitoring_until_configured);
    RUN_TEST(test_core_tx_decision_after_latched_fault);
    RUN_TEST(test_reconfigure_touches_no_privileged_registers);
    RUN_TEST(test_clear_faults_requires_unlocked);
    RUN_TEST(test_seqlock_retry_bound);
    RUN_TEST(test_hw_fault_branch_closure);
    RUN_TEST(test_inverter_if_snapshot_read_failure);
    RUN_TEST(test_bounded_init_poll_leave_limit_minus_one);
    RUN_TEST(test_bounded_init_poll_enter_limit_minus_one);
    RUN_TEST(test_bounded_init_poll_never_follows);
    RUN_TEST(test_bounded_seqlock_limit_minus_one_success);
    RUN_TEST(test_bounded_seqlock_never_consistent);
    RUN_TEST(test_bounded_eeprom_wait_limit_minus_one_success);
    RUN_TEST(test_bounded_eeprom_wait_never_arrives);
    RUN_TEST(test_codec_zero_check_last_byte);
    RUN_TEST(test_eeprom_get_rsp_dlc);
    RUN_TEST(test_bit_timing_last_entry_and_past_table);
    RUN_TEST(test_rx_pop_payload_and_flags);
    RUN_TEST(test_drain_exactly_16_frames);
    RUN_TEST(test_isr_drain_leaves_17th_pending);
    RUN_TEST(test_cycle_drain_leaves_17th_pending);
    return UNITY_END();
}
