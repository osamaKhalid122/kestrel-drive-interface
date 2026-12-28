#if defined(ETH_NET_HOST_TEST) && defined(BUILD_PROFILE_RELEASE)
#error "ETH_NET_HOST_TEST hooks must not be compiled in a RELEASE build"
#endif
#include "unity.h"

#include <string.h>

#include "contract_stubs.h"
#include "drv_dp83tc812.h"
#include "drv_eth_mac.h"
#include "svc_eth.h"
#include "fakes/eth_bsp_fake.h"
static bool m_exhaust_on_read;
static uint32_t s_calls_at_exhaust;
void svc_eth_test_exhaust_budget(void);
#include "osal.h"
osal_mutex_handle_t s_client_mutex_peek(void);

const void *eth_mac_rx_desc_storage(void);
const void *eth_mac_tx_desc_storage(void);
const void *eth_mac_rx_buf_storage(void);
const void *eth_mac_tx_buf_storage(void);

/* Host MDIO/GPIO model for the DP83TC812. */
#define MODEL_REGS 32u
static uint16_t m_c22[MODEL_REGS];
static uint16_t m_mmd[MODEL_REGS][4]; /* small model: index by reg & 3 for role reg */
static uint16_t m_mmd_addr;
static uint16_t m_mmd_devad;
static uint32_t m_tick;
static uint32_t m_fail_after;   /* fail MDIO when countdown reaches 0; UINT32_MAX = never */
static bool m_rst_low;
static uint32_t m_release_tick;
static uint32_t m_assert_count;

extern void (*svc_eth_test_copy_hook)(void);
void svc_eth_test_publish(void);
void svc_eth_test_bump_seq(void);

static bool tick_fail(void)
{
    bool fail = false;
    if (m_fail_after != UINT32_MAX) {
        if (m_fail_after == 0u) {
            fail = true;
        } else {
            m_fail_after--;
        }
    }
    return fail;
}

/* WP5-L-01: log of clause-22 registers read through MDIO, in call order. */
#define MDIO_LOG_CAP (64u)
static uint8_t s_mdio_log[MDIO_LOG_CAP];
static uint32_t s_mdio_log_len;
static bool s_mdio_log_on;

static bool model_read(uint8_t phy_addr, uint8_t reg, uint16_t *out_val)
{
    (void)phy_addr;
    if (tick_fail()) {
        return false;
    }
    if (m_exhaust_on_read) {
        svc_eth_test_exhaust_budget();
        m_exhaust_on_read = false; /* one-shot: count at the exhausting call */
        s_calls_at_exhaust = eth_bsp_fake_mdio_read_count + eth_bsp_fake_mdio_write_count;
    }
    if (s_mdio_log_on && (s_mdio_log_len < MDIO_LOG_CAP)) {
        s_mdio_log[s_mdio_log_len] = reg;
        s_mdio_log_len++;
    }
    if (reg == DP83TC812_REG_ADDAR) {
        *out_val = m_mmd[m_mmd_devad][m_mmd_addr & 3u];
    } else {
        *out_val = m_c22[reg];
    }
    return true;
}

/* Separate data-phase tracking: REGCR function bit stored in m_func. */
static uint16_t m_func;
static bool model_write2(uint8_t phy_addr, uint8_t reg, uint16_t val)
{
    (void)phy_addr;
    if (tick_fail()) {
        return false;
    }
    if (reg == DP83TC812_REG_REGCR) {
        m_func = (uint16_t)((val >> 14u) & 1u);
        m_mmd_devad = (uint16_t)(val & 0x1Fu);
    } else if (reg == DP83TC812_REG_ADDAR) {
        if (m_func == 0u) {
            m_mmd_addr = val;
        } else {
            m_mmd[m_mmd_devad][m_mmd_addr & 3u] = val;
        }
    } else {
        m_c22[reg] = val;
    }
    return true;
}

static void model_assert(void)
{
    m_rst_low = true;
    m_assert_count++;
}

static void model_release(void)
{
    m_rst_low = false;
    m_release_tick = m_tick;
}

static uint32_t model_tick(void)
{
    return m_tick;
}

static eth_hw_port_t s_port_copy;
#define s_port s_port_copy
void eth_bsp_fake_bind_phy(bool (*rd)(uint8_t, uint8_t, uint16_t *),
                           bool (*wr)(uint8_t, uint8_t, uint16_t),
                           uint32_t (*tick)(void));

static dp83tc812_t s_phy;

static void bring_ready(void)
{
    TEST_ASSERT_EQUAL_INT(ETH_IF_OK, dp83tc812_init(&s_phy, &s_port, 0u));
    TEST_ASSERT_EQUAL_INT(ETH_IF_OK, dp83tc812_reset_start(&s_phy));
    m_tick += DP83TC812_RESET_LOW_MIN_MS;
    TEST_ASSERT_EQUAL_INT(ETH_IF_OK, dp83tc812_reset_poll(&s_phy));
    m_tick += DP83TC812_POST_RESET_WAIT_MS;
    TEST_ASSERT_EQUAL_INT(ETH_IF_OK, dp83tc812_reset_poll(&s_phy));
    TEST_ASSERT_EQUAL_INT(DP83TC812_RST_READY, dp83tc812_reset_state(&s_phy));
}

void setUp(void)
{
    (void)memset(m_c22, 0, sizeof(m_c22));
    (void)memset(m_mmd, 0, sizeof(m_mmd));
    m_c22[DP83TC812_REG_PHYIDR1] = ETH_PHY_EXPECTED_ID1;
    m_c22[DP83TC812_REG_PHYIDR2] = ETH_PHY_EXPECTED_ID2;
    m_mmd[DP83TC812_MMD1_DEVAD][ETH_PHY_ROLE_REG_ADDR & 3u] = 0x8000u;
    m_tick = 100u;
    m_fail_after = UINT32_MAX;
    m_rst_low = true;
    m_release_tick = 0u;
    m_assert_count = 0u;
    m_func = 0u;
    m_mmd_addr = 0u;
    m_mmd_devad = 0u;
    osal_stub_reset();
    eth_bsp_fake_reset();
    eth_bsp_fake_bind_phy(model_read, model_write2, model_tick);
    s_port_copy = *eth_bsp_fake_if();
    /* MDIO goes through the fake hooks (counters, one-shot read hook), which call the model. */
    s_port_copy.phy_reset_assert = model_assert;
    s_port_copy.phy_reset_release = model_release;
    s_port_copy.tick_ms = model_tick;
    svc_eth_test_copy_hook = NULL;
}

void tearDown(void)
{
}

static void test_init_param_checks(void)
{
    eth_hw_port_t bad = s_port;
    TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_PARAM, dp83tc812_init(NULL, &s_port, 0u));
    TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_PARAM, dp83tc812_init(&s_phy, NULL, 0u));
    TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_PARAM, dp83tc812_init(&s_phy, &s_port, 32u));
    bad.mdio_read = NULL;
    TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_PARAM, dp83tc812_init(&s_phy, &bad, 0u));
    bad = s_port; bad.mdio_write = NULL;
    TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_PARAM, dp83tc812_init(&s_phy, &bad, 0u));
    bad = s_port; bad.phy_reset_assert = NULL;
    TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_PARAM, dp83tc812_init(&s_phy, &bad, 0u));
    bad = s_port; bad.phy_reset_release = NULL;
    TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_PARAM, dp83tc812_init(&s_phy, &bad, 0u));
    bad = s_port; bad.tick_ms = NULL;
    TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_PARAM, dp83tc812_init(&s_phy, &bad, 0u));
    TEST_ASSERT_EQUAL_INT(ETH_IF_OK, dp83tc812_init(&s_phy, &s_port, 31u));
    TEST_ASSERT_EQUAL_INT(DP83TC812_RST_IDLE, dp83tc812_reset_state(&s_phy));
    TEST_ASSERT_EQUAL_INT(DP83TC812_RST_FAILED, dp83tc812_reset_state(NULL));
}

static void test_reset_timing(void)
{
    TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_PARAM, dp83tc812_reset_start(NULL));
    TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_PARAM, dp83tc812_reset_poll(NULL));
    TEST_ASSERT_EQUAL_INT(ETH_IF_OK, dp83tc812_init(&s_phy, &s_port, 0u));
    TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_PARAM, dp83tc812_reset_start(&(dp83tc812_t){0}));
    TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_PARAM, dp83tc812_reset_poll(&(dp83tc812_t){0}));
    TEST_ASSERT_EQUAL_INT(ETH_IF_OK, dp83tc812_reset_start(&s_phy));
    TEST_ASSERT_EQUAL_UINT32(1u, m_assert_count);
    TEST_ASSERT_TRUE(m_rst_low);
    /* Too early: still asserted. */
    m_tick += DP83TC812_RESET_LOW_MIN_MS - 1u;
    TEST_ASSERT_EQUAL_INT(ETH_IF_OK, dp83tc812_reset_poll(&s_phy));
    TEST_ASSERT_TRUE(m_rst_low);
    TEST_ASSERT_EQUAL_INT(DP83TC812_RST_ASSERTED, dp83tc812_reset_state(&s_phy));
    m_tick += 1u;
    TEST_ASSERT_EQUAL_INT(ETH_IF_OK, dp83tc812_reset_poll(&s_phy));
    TEST_ASSERT_FALSE(m_rst_low);
    TEST_ASSERT_EQUAL_INT(DP83TC812_RST_WAIT_SMI, dp83tc812_reset_state(&s_phy));
    /* MDIO refused before T6.2 elapsed. */
    {
        uint16_t v = 0u;
        TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_NOT_INIT, dp83tc812_read_reg(&s_phy, 2u, &v));
    }
    m_tick += DP83TC812_POST_RESET_WAIT_MS - 1u;
    TEST_ASSERT_EQUAL_INT(ETH_IF_OK, dp83tc812_reset_poll(&s_phy));
    TEST_ASSERT_EQUAL_INT(DP83TC812_RST_WAIT_SMI, dp83tc812_reset_state(&s_phy));
    m_tick += 1u;
    TEST_ASSERT_EQUAL_INT(ETH_IF_OK, dp83tc812_reset_poll(&s_phy));
    TEST_ASSERT_EQUAL_INT(DP83TC812_RST_READY, dp83tc812_reset_state(&s_phy));
    /* Poll in READY is a no-op. */
    TEST_ASSERT_EQUAL_INT(ETH_IF_OK, dp83tc812_reset_poll(&s_phy));
    TEST_ASSERT_EQUAL_INT(DP83TC812_RST_READY, dp83tc812_reset_state(&s_phy));
    /* Poll in IDLE is a no-op. */
    TEST_ASSERT_EQUAL_INT(ETH_IF_OK, dp83tc812_init(&s_phy, &s_port, 0u));
    TEST_ASSERT_EQUAL_INT(ETH_IF_OK, dp83tc812_reset_poll(&s_phy));
    TEST_ASSERT_EQUAL_INT(DP83TC812_RST_IDLE, dp83tc812_reset_state(&s_phy));
}

static void test_reset_tick_wrap(void)
{
    TEST_ASSERT_EQUAL_INT(ETH_IF_OK, dp83tc812_init(&s_phy, &s_port, 0u));
    m_tick = UINT32_MAX - 1u;
    TEST_ASSERT_EQUAL_INT(ETH_IF_OK, dp83tc812_reset_start(&s_phy));
    m_tick = 1u; /* wrapped: elapsed 3 ms */
    TEST_ASSERT_EQUAL_INT(ETH_IF_OK, dp83tc812_reset_poll(&s_phy));
    TEST_ASSERT_EQUAL_INT(DP83TC812_RST_WAIT_SMI, dp83tc812_reset_state(&s_phy));
}

static void test_phy_id(void)
{
    bring_ready();
    TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_PARAM, dp83tc812_check_id(NULL));
    TEST_ASSERT_EQUAL_INT(ETH_IF_OK, dp83tc812_check_id(&s_phy));
    TEST_ASSERT_TRUE(s_phy.phy_id_ok);
    m_c22[DP83TC812_REG_PHYIDR2] = 0xA270u;
    TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_PHY_ID_MISMATCH, dp83tc812_check_id(&s_phy));
    TEST_ASSERT_FALSE(s_phy.phy_id_ok);
    m_c22[DP83TC812_REG_PHYIDR2] = ETH_PHY_EXPECTED_ID2;
    m_c22[DP83TC812_REG_PHYIDR1] = 0x2001u;
    TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_PHY_ID_MISMATCH, dp83tc812_check_id(&s_phy));
    m_fail_after = 0u;
    TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_MDIO_TIMEOUT, dp83tc812_check_id(&s_phy));
    m_fail_after = 1u;
    TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_MDIO_TIMEOUT, dp83tc812_check_id(&s_phy));
}

static void test_clause22_and_timeouts(void)
{
    uint16_t v = 0u;
    bring_ready();
    TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_PARAM, dp83tc812_read_reg(NULL, 1u, &v));
    TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_PARAM, dp83tc812_read_reg(&s_phy, 1u, NULL));
    TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_PARAM, dp83tc812_read_reg(&s_phy, 32u, &v));
    TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_PARAM, dp83tc812_write_reg(NULL, 1u, 0u));
    TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_PARAM, dp83tc812_write_reg(&s_phy, 32u, 0u));
    TEST_ASSERT_EQUAL_INT(ETH_IF_OK, dp83tc812_write_reg(&s_phy, 0x10u, 0x1234u));
    TEST_ASSERT_EQUAL_INT(ETH_IF_OK, dp83tc812_read_reg(&s_phy, 0x10u, &v));
    TEST_ASSERT_EQUAL_HEX16(0x1234u, v);
    m_fail_after = 0u;
    TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_MDIO_TIMEOUT, dp83tc812_read_reg(&s_phy, 0x10u, &v));
    TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_MDIO_TIMEOUT, dp83tc812_write_reg(&s_phy, 0x10u, 1u));
    {
        dp83tc812_t no_port = s_phy;
        no_port.port = NULL;
        TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_NOT_INIT, dp83tc812_read_reg(&no_port, 1u, &v));
        TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_NOT_INIT, dp83tc812_write_reg(&no_port, 1u, 0u));
    }
    {
        dp83tc812_t idle = s_phy;
        idle.reset_state = DP83TC812_RST_IDLE;
        TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_NOT_INIT, dp83tc812_write_reg(&idle, 1u, 0u));
    }
}

static void test_mmd_and_role(void)
{
    uint16_t v = 0u;
    bring_ready();
    TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_PARAM, dp83tc812_read_mmd(&s_phy, 32u, 0x1834u, &v));
    TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_PARAM, dp83tc812_read_mmd(&s_phy, 1u, 0x1834u, NULL));
    TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_PARAM, dp83tc812_write_mmd(&s_phy, 32u, 0x1834u, 0u));
    TEST_ASSERT_EQUAL_INT(ETH_IF_OK, dp83tc812_read_mmd(&s_phy, 1u, ETH_PHY_ROLE_REG_ADDR, &v));
    TEST_ASSERT_EQUAL_HEX16(0x8000u, v);

    TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_PARAM, dp83tc812_set_role(&s_phy, (eth_role_t)7));
    TEST_ASSERT_EQUAL_INT(ETH_IF_OK, dp83tc812_set_role(&s_phy, ETH_ROLE_LEADER));
    TEST_ASSERT_EQUAL_HEX16(0xC000u, m_mmd[1][ETH_PHY_ROLE_REG_ADDR & 3u]);
    TEST_ASSERT_EQUAL_INT(ETH_ROLE_LEADER, s_phy.role);
    TEST_ASSERT_EQUAL_INT(ETH_IF_OK, dp83tc812_set_role(&s_phy, ETH_ROLE_FOLLOWER));
    TEST_ASSERT_EQUAL_HEX16(0x8000u, m_mmd[1][ETH_PHY_ROLE_REG_ADDR & 3u]);
    TEST_ASSERT_EQUAL_INT(ETH_ROLE_FOLLOWER, s_phy.role);

    /* Timeouts at each MMD step. */
    m_fail_after = 0u;
    TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_MDIO_TIMEOUT, dp83tc812_read_mmd(&s_phy, 1u, 0x1834u, &v));
    TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_MDIO_TIMEOUT, dp83tc812_write_mmd(&s_phy, 1u, 0x1834u, 0u));
    m_fail_after = 1u;
    TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_MDIO_TIMEOUT, dp83tc812_read_mmd(&s_phy, 1u, 0x1834u, &v));
    m_fail_after = 2u;
    TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_MDIO_TIMEOUT, dp83tc812_read_mmd(&s_phy, 1u, 0x1834u, &v));
    m_fail_after = 3u;
    TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_MDIO_TIMEOUT, dp83tc812_read_mmd(&s_phy, 1u, 0x1834u, &v));
    m_fail_after = 3u;
    TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_MDIO_TIMEOUT, dp83tc812_write_mmd(&s_phy, 1u, 0x1834u, 0u));
    m_fail_after = 0u;
    TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_MDIO_TIMEOUT, dp83tc812_set_role(&s_phy, ETH_ROLE_LEADER));
    m_fail_after = 4u;
    TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_MDIO_TIMEOUT, dp83tc812_set_role(&s_phy, ETH_ROLE_LEADER));
}

static void test_link_and_irq(void)
{
    eth_link_state_t l = ETH_LINK_ERROR;
    bring_ready();
    TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_PARAM, dp83tc812_read_link(&s_phy, NULL));
    m_c22[DP83TC812_REG_BMSR] = 0x0004u;
    TEST_ASSERT_EQUAL_INT(ETH_IF_OK, dp83tc812_read_link(&s_phy, &l));
    TEST_ASSERT_EQUAL_INT(ETH_LINK_UP, l);
    m_c22[DP83TC812_REG_BMSR] = 0x0000u;
    TEST_ASSERT_EQUAL_INT(ETH_IF_OK, dp83tc812_read_link(&s_phy, &l));
    TEST_ASSERT_EQUAL_INT(ETH_LINK_DOWN, l);
    m_fail_after = 0u;
    TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_MDIO_TIMEOUT, dp83tc812_read_link(&s_phy, &l));
    TEST_ASSERT_EQUAL_INT(ETH_LINK_ERROR, l);
    m_fail_after = 1u;
    TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_MDIO_TIMEOUT, dp83tc812_read_link(&s_phy, &l));

    m_fail_after = UINT32_MAX;
    m_c22[DP83TC812_REG_MISR1] = 0x0001u;
    TEST_ASSERT_EQUAL_INT(ETH_IF_OK, dp83tc812_enable_link_irq(&s_phy));
    TEST_ASSERT_EQUAL_HEX16(0x0021u, m_c22[DP83TC812_REG_MISR1]);
    m_fail_after = 0u;
    TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_MDIO_TIMEOUT, dp83tc812_enable_link_irq(&s_phy));
    m_fail_after = 1u;
    TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_MDIO_TIMEOUT, dp83tc812_enable_link_irq(&s_phy));
}

static void test_mac(void)
{
    eth_mac_t mac;
    TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_PARAM, eth_mac_init(NULL, &s_port));
    TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_PARAM, eth_mac_on_bus_error(NULL));
    TEST_ASSERT_EQUAL_UINT32(0u, eth_mac_bus_error_count(NULL));
    TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_NOT_INIT, eth_mac_on_bus_error(&(eth_mac_t){0}));
    TEST_ASSERT_EQUAL_INT(ETH_IF_OK, eth_mac_init(&mac, &s_port));
    TEST_ASSERT_EQUAL_UINT32(0u, eth_mac_bus_error_count(&mac));
    TEST_ASSERT_EQUAL_INT(ETH_IF_OK, eth_mac_on_bus_error(&mac));
    TEST_ASSERT_EQUAL_UINT32(1u, eth_mac_bus_error_count(&mac));
    mac.bus_error_count = UINT32_MAX;
    TEST_ASSERT_EQUAL_INT(ETH_IF_OK, eth_mac_on_bus_error(&mac));
    TEST_ASSERT_EQUAL_UINT32(UINT32_MAX, eth_mac_bus_error_count(&mac));
    /* ES0491 2.24.4: DA set (bit 1), TXPR clear (bit 11). */
    TEST_ASSERT_EQUAL_HEX32(0x2u, eth_mac_dmamr_value());
    /* ES0491 2.24.8 */
    TEST_ASSERT_FALSE(eth_mac_rxiwtr_is_legal(0x00010000u));
    TEST_ASSERT_TRUE(eth_mac_rxiwtr_is_legal(0x00000000u));
    TEST_ASSERT_TRUE(eth_mac_rxiwtr_is_legal(0x00010001u));
    TEST_ASSERT_TRUE(eth_mac_rxiwtr_is_legal(0x00000005u));
}

static void race_hook(void)
{
    svc_eth_test_publish();
}

static void svc_ready(void)
{
    uint32_t i;
    TEST_ASSERT_EQUAL_INT(ETH_IF_OK, svc_eth_init(&s_port, 0u));
    for (i = 0u; i < 6u; i++) {
        m_tick += 1u;
        (void)svc_eth_step();
    }
}

static void test_service_lifecycle(void)
{
    eth_snapshot_t snap;
    uint16_t v = 0u;
    TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_NOT_INIT, eth_if_get_snapshot(&snap));
    TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_PARAM, eth_if_get_snapshot(NULL));
    TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_NOT_INIT, svc_eth_step());
    TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_PARAM, svc_eth_init(NULL, 0u));
    TEST_ASSERT_FALSE(svc_eth_is_initialised());

    svc_ready();
    TEST_ASSERT_TRUE(svc_eth_is_initialised());
    TEST_ASSERT_FALSE(m_rst_low);
    TEST_ASSERT_EQUAL_INT(ETH_IF_OK, eth_if_get_snapshot(&snap));
    TEST_ASSERT_TRUE(snap.phy_id_ok);
    TEST_ASSERT_EQUAL_HEX16(ETH_PHY_EXPECTED_ID1, snap.phy_id1);
    TEST_ASSERT_EQUAL_INT(ETH_LINK_DOWN, snap.link_state);

    /* Link up then down transitions. */
    m_c22[DP83TC812_REG_BMSR] = 0x0004u;
    TEST_ASSERT_EQUAL_INT(ETH_IF_OK, svc_eth_step());
    TEST_ASSERT_EQUAL_INT(ETH_IF_OK, svc_eth_step());
    TEST_ASSERT_EQUAL_INT(ETH_IF_OK, eth_if_get_snapshot(&snap));
    TEST_ASSERT_EQUAL_INT(ETH_LINK_UP, snap.link_state);
    TEST_ASSERT_EQUAL_UINT32(1u, snap.link_up_count);
    m_c22[DP83TC812_REG_BMSR] = 0x0000u;
    TEST_ASSERT_EQUAL_INT(ETH_IF_OK, svc_eth_step());
    TEST_ASSERT_EQUAL_INT(ETH_IF_OK, eth_if_get_snapshot(&snap));
    TEST_ASSERT_EQUAL_UINT32(1u, snap.link_down_count);
    /* Link read error path. */
    m_fail_after = 0u;
    (void)svc_eth_step();
    m_fail_after = UINT32_MAX;

    TEST_ASSERT_EQUAL_INT(ETH_IF_OK, eth_if_phy_read_reg(2u, &v));
    TEST_ASSERT_EQUAL_HEX16(ETH_PHY_EXPECTED_ID1, v);
    TEST_ASSERT_EQUAL_INT(ETH_IF_OK, eth_if_phy_read_mmd(1u, ETH_PHY_ROLE_REG_ADDR, &v));

    TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_PARAM, eth_if_set_role((eth_role_t)9));
    TEST_ASSERT_EQUAL_INT(ETH_IF_OK, eth_if_set_role(ETH_ROLE_LEADER));
    TEST_ASSERT_EQUAL_INT(ETH_IF_OK, eth_if_get_snapshot(&snap));
    TEST_ASSERT_EQUAL_INT(ETH_ROLE_LEADER, snap.role);
    m_fail_after = 0u;
    TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_MDIO_TIMEOUT, eth_if_set_role(ETH_ROLE_FOLLOWER));
    m_fail_after = UINT32_MAX;

    /* Snapshot torn-read retry: bounded, returns BUS_ERROR if never stable. */
    svc_eth_test_copy_hook = race_hook;
    TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_BUS_ERROR, eth_if_get_snapshot(&snap));
    svc_eth_test_copy_hook = svc_eth_test_bump_seq;
    TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_BUS_ERROR, eth_if_get_snapshot(&snap));
    svc_eth_test_copy_hook = NULL;

    static uint8_t big[ETH_IF_MAX_PAYLOAD + 1u];
    TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_PARAM, eth_if_publish_telemetry(NULL, 1u));
    TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_PARAM, eth_if_publish_telemetry(big, 0u));
    TEST_ASSERT_EQUAL_UINT32(1472u, ETH_IF_MAX_PAYLOAD);
    TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_PARAM, eth_if_publish_telemetry(big, 1473u)); /* boundary 1473 */
    TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_UNSUPPORTED, eth_if_publish_telemetry(big, 1u));
    TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_UNSUPPORTED, eth_if_publish_telemetry(big, 1472u)); /* boundary 1472 */

    svc_eth_task(NULL);
}

static void test_service_not_init_reads(void)
{
    uint16_t v = 0u;
    /* Force uninitialised by failing init. */
    TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_PARAM, svc_eth_init(&s_port, 40u));
    TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_NOT_INIT, eth_if_set_role(ETH_ROLE_LEADER));
    TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_NOT_INIT, eth_if_phy_read_reg(2u, &v));
    TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_PARAM, eth_if_phy_read_reg(2u, NULL));
    TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_PARAM, eth_if_phy_read_reg(40u, &v));
    TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_NOT_INIT, eth_if_phy_read_mmd(1u, 0x1834u, &v));
    TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_PARAM, eth_if_phy_read_mmd(1u, 0x1834u, NULL));
    TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_PARAM, eth_if_phy_read_mmd(40u, 0x1834u, &v));
}


extern bool svc_eth_test_pump_on_wait;

static void test_reset_readback(void)
{
    /* Readback present, PB0 still low: WP5 releases after the minimum low time. */
    s_port.phy_reset_is_released = eth_bsp_fake_if()->phy_reset_is_released;
    TEST_ASSERT_NULL(s_port.phy_reset_is_released);
    eth_bsp_fake_use_readback = true;
    s_port = *eth_bsp_fake_if();
    s_port.phy_reset_assert = model_assert; s_port.phy_reset_release = model_release;
    s_port.tick_ms = model_tick;
    TEST_ASSERT_NOT_NULL(s_port.phy_reset_is_released);
    TEST_ASSERT_EQUAL_INT(ETH_IF_OK, dp83tc812_init(&s_phy, &s_port, 0u));
    TEST_ASSERT_EQUAL_INT(ETH_IF_OK, dp83tc812_reset_start(&s_phy));
    TEST_ASSERT_EQUAL_INT(DP83TC812_RST_ASSERTED, dp83tc812_reset_state(&s_phy));
    TEST_ASSERT_EQUAL_INT(ETH_IF_OK, dp83tc812_reset_poll(&s_phy));
    TEST_ASSERT_EQUAL_INT(DP83TC812_RST_ASSERTED, dp83tc812_reset_state(&s_phy));
    m_tick += DP83TC812_RESET_LOW_MIN_MS;
    TEST_ASSERT_EQUAL_INT(ETH_IF_OK, dp83tc812_reset_poll(&s_phy));
    TEST_ASSERT_EQUAL_INT(DP83TC812_RST_WAIT_SMI, dp83tc812_reset_state(&s_phy));
    TEST_ASSERT_FALSE(m_rst_low);

    /* WP1 releases PB0 while WP5 is waiting: WP5 observes it and starts T6.2. */
    TEST_ASSERT_EQUAL_INT(ETH_IF_OK, dp83tc812_reset_start(&s_phy));
    eth_bsp_fake_rst_released = true;
    TEST_ASSERT_EQUAL_INT(ETH_IF_OK, dp83tc812_reset_poll(&s_phy));
    TEST_ASSERT_EQUAL_INT(DP83TC812_RST_WAIT_SMI, dp83tc812_reset_state(&s_phy));
    TEST_ASSERT_TRUE(m_rst_low); /* WP5 did not drive the release itself */

    /* WP1 released before eth_net ran: no re-assert, wait T6.2 from observation. */
    uint32_t asserts = m_assert_count;
    TEST_ASSERT_EQUAL_INT(ETH_IF_OK, dp83tc812_reset_start(&s_phy));
    TEST_ASSERT_EQUAL_UINT32(asserts, m_assert_count);
    TEST_ASSERT_EQUAL_INT(DP83TC812_RST_WAIT_SMI, dp83tc812_reset_state(&s_phy));
    TEST_ASSERT_EQUAL_INT(ETH_IF_OK, dp83tc812_reset_poll(&s_phy));
    TEST_ASSERT_EQUAL_INT(DP83TC812_RST_WAIT_SMI, dp83tc812_reset_state(&s_phy));
    m_tick += DP83TC812_POST_RESET_WAIT_MS;
    TEST_ASSERT_EQUAL_INT(ETH_IF_OK, dp83tc812_reset_poll(&s_phy));
    TEST_ASSERT_EQUAL_INT(DP83TC812_RST_READY, dp83tc812_reset_state(&s_phy));
}

static void test_mac_phase_b(void)
{
    eth_mac_t mac;
    bool rec = true;
    eth_hw_port_t bad = s_port;
    TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_PARAM, eth_mac_init(&mac, NULL));
    TEST_ASSERT_FALSE(mac.initialised);
    bad.mac_read = NULL;
    TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_PARAM, eth_mac_init(&mac, &bad));
    bad = s_port; bad.mac_write = NULL;
    TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_PARAM, eth_mac_init(&mac, &bad));
    bad = s_port; bad.dma_desc_write = NULL;
    TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_PARAM, eth_mac_init(&mac, &bad));
    bad = s_port; bad.dma_desc_read = NULL;
    TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_PARAM, eth_mac_init(&mac, &bad));
    bad = s_port; bad.dma_desc_addr = NULL;
    TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_PARAM, eth_mac_init(&mac, &bad));
    bad = s_port; bad.dma_buf_addr = NULL;
    TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_PARAM, eth_mac_init(&mac, &bad));

    TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_PARAM, eth_mac_configure(NULL));
    TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_NOT_INIT, eth_mac_configure(&(eth_mac_t){0}));
    TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_PARAM, eth_mac_poll_bus_error(NULL, &rec));
    TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_PARAM, eth_mac_poll_bus_error(&mac, NULL));
    TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_NOT_INIT, eth_mac_poll_bus_error(&(eth_mac_t){0}, &rec));

    TEST_ASSERT_EQUAL_INT(ETH_IF_OK, eth_mac_init(&mac, &s_port));
    /* Not configured: poll does nothing. */
    TEST_ASSERT_EQUAL_INT(ETH_IF_OK, eth_mac_poll_bus_error(&mac, &rec));
    TEST_ASSERT_FALSE(rec);

    eth_bsp_fake_regs[ETH_MACCR_OFFSET / 4u] = ETH_MACCR_ARPEN_Msk | 0x1u;
    eth_bsp_fake_regs[ETH_DMACRXIWTR_OFFSET / 4u] = 0x00010000u; /* illegal RWTU */
    TEST_ASSERT_EQUAL_INT(ETH_IF_OK, eth_mac_configure(&mac));
    TEST_ASSERT_EQUAL_HEX32(ETH_DMAMR_DA_Msk, eth_bsp_fake_regs[ETH_DMAMR_OFFSET / 4u]);
    TEST_ASSERT_EQUAL_HEX32(ETH_MTLTXQOMR_TSF_Msk | ETH_MTLTXQOMR_TXQEN_EN,
                            eth_bsp_fake_regs[ETH_MTLTXQOMR_OFFSET / 4u]);
    TEST_ASSERT_EQUAL_HEX32(0x1u, eth_bsp_fake_regs[ETH_MACCR_OFFSET / 4u]);
    TEST_ASSERT_EQUAL_HEX32(0u, eth_bsp_fake_regs[ETH_DMACRXIWTR_OFFSET / 4u]);
    TEST_ASSERT_EQUAL_UINT32(3u, eth_bsp_fake_regs[ETH_DMACTXRLR_OFFSET / 4u]);
    TEST_ASSERT_EQUAL_UINT32(7u, eth_bsp_fake_regs[ETH_DMACRXRLR_OFFSET / 4u]);
    TEST_ASSERT_EQUAL_HEX32(0x30000080u, eth_bsp_fake_regs[ETH_DMACTXDLAR_OFFSET / 4u]);
    TEST_ASSERT_EQUAL_HEX32(0x30000000u, eth_bsp_fake_regs[ETH_DMACRXDLAR_OFFSET / 4u]);
    TEST_ASSERT_EQUAL_HEX32(0x30000080u, eth_bsp_fake_regs[ETH_DMACRXDTPR_OFFSET / 4u]);
    TEST_ASSERT_EQUAL_HEX32(0x300000C0u, eth_bsp_fake_rx_desc[0][0]);
    TEST_ASSERT_EQUAL_HEX32(ETH_MAC_RDES3_OWN_Msk | ETH_MAC_RDES3_BUF1V_Msk, eth_bsp_fake_rx_desc[7][3]);
    TEST_ASSERT_EQUAL_HEX32(0u, eth_bsp_fake_tx_desc[3][3]);
    TEST_ASSERT_EQUAL_HEX32(0x300030C0u, eth_bsp_fake_tx_desc[0][0]);
    /* Every TX descriptor carries its buffer address (drv_eth_mac.c TX descriptor loop). */
    for (uint32_t t = 0u; t < 4u; t++) {
        TEST_ASSERT_EQUAL_HEX32(0x300030C0u + (t * 1536u), eth_bsp_fake_tx_desc[t][0]);
        TEST_ASSERT_EQUAL_HEX32(0u, eth_bsp_fake_tx_desc[t][3]);
    }

    /* Legal RXIWTR left alone. */
    eth_bsp_fake_regs[ETH_DMACRXIWTR_OFFSET / 4u] = 0x00010005u;
    TEST_ASSERT_EQUAL_INT(ETH_IF_OK, eth_mac_configure(&mac));
    TEST_ASSERT_EQUAL_HEX32(0x00010005u, eth_bsp_fake_regs[ETH_DMACRXIWTR_OFFSET / 4u]);

    /* No bus error. */
    TEST_ASSERT_EQUAL_INT(ETH_IF_OK, eth_mac_poll_bus_error(&mac, &rec));
    TEST_ASSERT_FALSE(rec);
    /* ES0491 2.24.2: FBE set -> soft reset, rebuild, count. */
    eth_bsp_fake_regs[ETH_DMACSR_OFFSET / 4u] = ETH_DMACSR_FBE_Msk;
    eth_bsp_fake_rx_desc[0][3] = 0u;
    TEST_ASSERT_EQUAL_INT(ETH_IF_OK, eth_mac_poll_bus_error(&mac, &rec));
    TEST_ASSERT_TRUE(rec);
    TEST_ASSERT_EQUAL_UINT32(1u, eth_mac_bus_error_count(&mac));
    TEST_ASSERT_EQUAL_HEX32(ETH_MAC_RDES3_OWN_Msk | ETH_MAC_RDES3_BUF1V_Msk, eth_bsp_fake_rx_desc[0][3]);

    /* Failures: SWR stuck, MAC access failure at each stage, bad alignment. */
    eth_bsp_fake_swr_stuck = true;
    TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_BUS_ERROR, eth_mac_configure(&mac));
    TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_BUS_ERROR, eth_mac_on_bus_error(&mac));
    eth_bsp_fake_swr_stuck = false;
    for (uint32_t k = 0u; k < 70u; k++) {
        eth_bsp_fake_fail_mac_after = k;
        (void)eth_mac_configure(&mac);
        eth_bsp_fake_fail_mac_after = k;
        (void)eth_mac_on_bus_error(&mac);
    }
    eth_bsp_fake_fail_mac_after = UINT32_MAX;
    eth_bsp_fake_bad_align = 2u;
    TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_BUS_ERROR, eth_mac_configure(&mac));
    eth_bsp_fake_bad_align = 0u;
    TEST_ASSERT_EQUAL_INT(ETH_IF_OK, eth_mac_configure(&mac));
    eth_bsp_fake_regs[ETH_DMACSR_OFFSET / 4u] = ETH_DMACSR_FBE_Msk;
    eth_bsp_fake_fail_mac_after = 0u;
    TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_BUS_ERROR, eth_mac_poll_bus_error(&mac, &rec));
    eth_bsp_fake_fail_mac_after = 1u;
    TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_BUS_ERROR, eth_mac_poll_bus_error(&mac, &rec));
    eth_bsp_fake_fail_mac_after = UINT32_MAX;

    TEST_ASSERT_NOT_NULL(eth_mac_rx_desc_storage());
    TEST_ASSERT_NOT_NULL(eth_mac_tx_desc_storage());
    TEST_ASSERT_NOT_NULL(eth_mac_rx_buf_storage());
    TEST_ASSERT_NOT_NULL(eth_mac_tx_buf_storage());
}


static void test_service_phase_b(void)
{
    eth_snapshot_t snap;
    uint16_t v = 0u;
    eth_hw_port_t bad;

    /* Missing INT hook rejected. */
    bad = s_port; bad.int_flag_take = NULL;
    TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_PARAM, svc_eth_init(&bad, 0u));
    bad = s_port; bad.mac_write = NULL;
    TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_PARAM, svc_eth_init(&bad, 0u));

    /* Request before PHY ready returns NOT_INIT. */
    TEST_ASSERT_EQUAL_INT(ETH_IF_OK, svc_eth_init(&s_port, 0u));
    TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_NOT_INIT, eth_if_phy_read_reg(2u, &v));

    svc_ready();
    /* Bring-up configured the MAC and enabled the link interrupt. */
    TEST_ASSERT_EQUAL_HEX32(ETH_DMAMR_DA_Msk, eth_bsp_fake_regs[ETH_DMAMR_OFFSET / 4u]);
    TEST_ASSERT_EQUAL_HEX16(DP83TC812_MISR1_LINK_CHG_EN_Msk, m_c22[DP83TC812_REG_MISR1] & DP83TC812_MISR1_LINK_CHG_EN_Msk);
    TEST_ASSERT_EQUAL_HEX16(0x8000u, m_mmd[1][ETH_PHY_ROLE_REG_ADDR & 3u]);

    /* INT_N: ISR sets flag only; step clears MISR1 and updates link. */
    svc_eth_int_isr();
    (void)svc_eth_step();
    TEST_ASSERT_EQUAL_INT(ETH_IF_OK, eth_if_get_snapshot(&snap));
    TEST_ASSERT_FALSE(snap.int_pending);
    eth_bsp_fake_int_flag = true;
    m_c22[DP83TC812_REG_BMSR] = 0x0004u;
    (void)svc_eth_step();
    TEST_ASSERT_EQUAL_INT(ETH_IF_OK, eth_if_get_snapshot(&snap));
    TEST_ASSERT_EQUAL_INT(ETH_LINK_UP, snap.link_state);

    /* Bus error during run is recovered and counted. */
    eth_bsp_fake_regs[ETH_DMACSR_OFFSET / 4u] = ETH_DMACSR_FBE_Msk;
    TEST_ASSERT_EQUAL_INT(ETH_IF_OK, svc_eth_step());
    TEST_ASSERT_EQUAL_INT(ETH_IF_OK, eth_if_get_snapshot(&snap));
    TEST_ASSERT_EQUAL_UINT32(1u, snap.bus_error_count);
    eth_bsp_fake_regs[ETH_DMACSR_OFFSET / 4u] = ETH_DMACSR_FBE_Msk;
    eth_bsp_fake_swr_stuck = true;
    TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_BUS_ERROR, svc_eth_step());
    eth_bsp_fake_swr_stuck = false;

    /* Client timeout: eth_net not pumped, request abandoned, then retired. */
    svc_eth_test_pump_on_wait = false;
    TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_MDIO_TIMEOUT, eth_if_phy_read_reg(2u, &v));
    TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_MDIO_TIMEOUT, eth_if_phy_read_mmd(1u, 0x1834u, &v));
    (void)svc_eth_step(); /* executes the timed-out requests; responses become stale */
    svc_eth_test_pump_on_wait = true;
    TEST_ASSERT_EQUAL_INT(ETH_IF_OK, eth_if_phy_read_reg(2u, &v));
    TEST_ASSERT_EQUAL_HEX16(ETH_PHY_EXPECTED_ID1, v);
    TEST_ASSERT_EQUAL_INT(ETH_IF_OK, eth_if_set_role(ETH_ROLE_FOLLOWER));

    /* PHY ID mismatch: bring-up records it, link stays unread. */
    m_c22[DP83TC812_REG_PHYIDR1] = 0x1234u;
    TEST_ASSERT_EQUAL_INT(ETH_IF_OK, svc_eth_init(&s_port, 0u));
    for (uint32_t i = 0u; i < 6u; i++) {
        m_tick += 1u;
        (void)svc_eth_step();
    }
    TEST_ASSERT_EQUAL_INT(ETH_IF_OK, eth_if_get_snapshot(&snap));
    TEST_ASSERT_FALSE(snap.phy_id_ok);
}


bool svc_eth_test_push_raw(uint32_t kind, uint32_t id);

static void test_coverage_edges(void)
{
    eth_mac_t mac;
    uint16_t v = 0u;
    osal_queue_storage_t qs;
    osal_mutex_storage_t ms;
    osal_queue_handle_t qh;
    osal_mutex_handle_t mh;
    uint8_t qb[16];

    TEST_ASSERT_EQUAL_INT(ETH_IF_OK, eth_mac_init(&mac, &s_port));
    eth_bsp_fake_desc_align_ring = 1u;
    TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_BUS_ERROR, eth_mac_configure(&mac));
    eth_bsp_fake_desc_align_ring = 2u;
    TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_BUS_ERROR, eth_mac_configure(&mac));
    eth_bsp_fake_desc_align_ring = 0u;
    eth_bsp_fake_fail_tail = true;
    TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_BUS_ERROR, eth_mac_configure(&mac));
    eth_bsp_fake_fail_tail = false;
    eth_bsp_fake_fail_buf[0] = true;
    TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_BUS_ERROR, eth_mac_configure(&mac));
    eth_bsp_fake_fail_buf[0] = false;
    eth_bsp_fake_fail_buf[1] = true;
    TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_BUS_ERROR, eth_mac_configure(&mac));
    eth_bsp_fake_fail_buf[1] = false;
    eth_bsp_fake_fail_rx_base = true;
    TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_BUS_ERROR, eth_mac_configure(&mac));
    eth_bsp_fake_fail_rx_base = false;
    eth_bsp_fake_fail_tx_base = true;
    TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_BUS_ERROR, eth_mac_configure(&mac));
    eth_bsp_fake_fail_tx_base = false;
    eth_bsp_fake_tx_buf_align = 4u;
    TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_BUS_ERROR, eth_mac_configure(&mac));
    eth_bsp_fake_tx_buf_align = 0u;
    eth_bsp_fake_bad_align = 4u;
    TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_BUS_ERROR, eth_mac_configure(&mac));
    eth_bsp_fake_bad_align = 0u;
    TEST_ASSERT_EQUAL_INT(ETH_IF_OK, eth_mac_configure(&mac));

    /* Queue create failure: exhaust the stub queue pool. */
    for (uint32_t i = 0u; i < 16u; i++) {
        (void)osal_queue_create_static(&qs, qb, 1u, 4u, &qh);
    }
    TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_BUS_ERROR, svc_eth_init(&s_port, 0u));
    osal_stub_reset();
    for (uint32_t i = 0u; i < 16u; i++) {
        (void)osal_mutex_create_static(&ms, &mh);
    }
    TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_BUS_ERROR, svc_eth_init(&s_port, 0u));
    osal_stub_reset();
    /* Response queue create failure: exhaust the queue pool. */
    for (uint32_t i = 0u; i < 15u; i++) {
        (void)osal_queue_create_static(&qs, qb, 1u, 4u, &qh);
    }
    TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_BUS_ERROR, svc_eth_init(&s_port, 0u));
    osal_stub_reset();

    svc_ready();
    TEST_ASSERT_EQUAL_INT(OSAL_OK, osal_mutex_lock(s_client_mutex_peek(), 0u));
    TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_BUS_ERROR, eth_if_set_role(ETH_ROLE_LEADER));
    TEST_ASSERT_EQUAL_INT(OSAL_OK, osal_mutex_unlock(s_client_mutex_peek()));

    /* Unknown request kind. */
    TEST_ASSERT_TRUE(svc_eth_test_push_raw(9u, 0u));
    (void)svc_eth_step();

    /* Fill the queue with stale requests, then a client send fails (queue full). */
    for (uint32_t i = 0u; i < SVC_ETH_REQUEST_QUEUE_DEPTH; i++) {
        TEST_ASSERT_TRUE(svc_eth_test_push_raw((uint32_t)SVC_ETH_REQ_READ_REG, 0xF000u + i));
    }
    TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_BUS_ERROR, eth_if_phy_read_reg(2u, &v));
    (void)svc_eth_step();
    TEST_ASSERT_EQUAL_INT(ETH_IF_OK, eth_if_phy_read_reg(2u, &v));
}


extern void (*svc_eth_test_before_recv)(void);

void svc_eth_test_set_next_id(uint32_t id);
void svc_eth_test_exhaust_budget(void);
extern uint32_t osal_tick_ms(void);
bool svc_eth_test_post_response(uint32_t id);
static uint32_t s_race_calls;
/* Simulates eth_net completing the request after the client decided to time out:
 * the response is posted right before the client looks at the response queue. */
static void race_late_reply(void)
{
    s_race_calls++;
    if (s_race_calls == 1u) {
        /* A late response from the previous (timed-out) request lands first. */
        (void)svc_eth_test_post_response(0x5A5Au);
    } else if (s_race_calls == 2u) {
        (void)svc_eth_step();
    } else {
        /* nothing */
    }
}

static void test_wp5_01_late_response(void)
{
    uint16_t v = 0u;
    svc_ready();

    /* (a) Timeout, then the late result is produced, then the NEXT request succeeds
     * and returns its own value, not the stale one. */
    m_c22[2] = ETH_PHY_EXPECTED_ID1;
    m_c22[3] = ETH_PHY_EXPECTED_ID2;
    svc_eth_test_pump_on_wait = false;
    TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_MDIO_TIMEOUT, eth_if_phy_read_reg(3u, &v));
    (void)svc_eth_step(); /* late result for the timed-out request (reg 3) */
    svc_eth_test_pump_on_wait = true;
    v = 0u;
    TEST_ASSERT_EQUAL_INT(ETH_IF_OK, eth_if_phy_read_reg(2u, &v));
    TEST_ASSERT_EQUAL_HEX16(ETH_PHY_EXPECTED_ID1, v);

    /* (b) The reply arrives after the wait gave up but before the client returns:
     * the late reply carries the old id and must not be taken as this result,
     * and the path must not wedge. */
    svc_eth_test_pump_on_wait = false;
    s_race_calls = 0u;
    svc_eth_test_before_recv = race_late_reply;
    v = 0xFFFFu;
    TEST_ASSERT_EQUAL_INT(ETH_IF_OK, eth_if_phy_read_reg(3u, &v));
    TEST_ASSERT_EQUAL_HEX16(ETH_PHY_EXPECTED_ID2, v);
    svc_eth_test_before_recv = NULL;
    svc_eth_test_pump_on_wait = true;
    v = 0u;
    TEST_ASSERT_EQUAL_INT(ETH_IF_OK, eth_if_phy_read_reg(2u, &v));
    TEST_ASSERT_EQUAL_HEX16(ETH_PHY_EXPECTED_ID1, v);
    TEST_ASSERT_EQUAL_INT(ETH_IF_OK, eth_if_set_role(ETH_ROLE_LEADER));

    /* req_id wrap skips 0. */
    svc_eth_test_set_next_id(UINT32_MAX);
    TEST_ASSERT_EQUAL_INT(ETH_IF_OK, eth_if_phy_read_reg(2u, &v));
}

static void test_wp5_02_int_during_misr(void)
{
    eth_snapshot_t snap;
    svc_ready();
    svc_eth_int_isr();
    (void)svc_eth_step();
    TEST_ASSERT_EQUAL_INT(ETH_IF_OK, eth_if_get_snapshot(&snap));
    TEST_ASSERT_FALSE(snap.int_pending);
    /* Flag raised again by the ISR is kept for the next step. */
    svc_eth_int_isr();
    svc_eth_test_publish();
    TEST_ASSERT_EQUAL_INT(ETH_IF_OK, eth_if_get_snapshot(&snap));
    TEST_ASSERT_TRUE(snap.int_pending);
    (void)svc_eth_step();
    TEST_ASSERT_EQUAL_INT(ETH_IF_OK, eth_if_get_snapshot(&snap));
    TEST_ASSERT_FALSE(snap.int_pending);

    /* WP5-07: an interrupt arrives DURING the MISR1 read. The flag was taken
     * before the read, so the new interrupt must stay pending for the next step. */
    svc_eth_int_isr();
    eth_bsp_fake_mdio_read_hook_reg = (uint8_t)DP83TC812_REG_MISR1;
    eth_bsp_fake_mdio_read_hook = svc_eth_int_isr;
    (void)svc_eth_step();
    TEST_ASSERT_NULL(eth_bsp_fake_mdio_read_hook); /* hook fired inside the MISR1 read */
    TEST_ASSERT_EQUAL_INT(ETH_IF_OK, eth_if_get_snapshot(&snap));
    TEST_ASSERT_TRUE(snap.int_pending);
    (void)svc_eth_step();
    TEST_ASSERT_EQUAL_INT(ETH_IF_OK, eth_if_get_snapshot(&snap));
    TEST_ASSERT_FALSE(snap.int_pending);
}

static uint32_t mdio_calls(void)
{
    return eth_bsp_fake_mdio_read_count + eth_bsp_fake_mdio_write_count;
}

static void mdio_calls_reset(void)
{
    eth_bsp_fake_mdio_read_count = 0u;
    eth_bsp_fake_mdio_write_count = 0u;
}

static void test_wp5_04_mdio_budget(void)
{
    uint32_t i;
    svc_ready();
    /* Queue more requests than one step's budget can serve: the budget caps
     * MDIO calls per step; requests beyond it fail with MDIO_TIMEOUT and the
     * next step gets a fresh budget. */
    for (i = 0u; i < SVC_ETH_REQUEST_QUEUE_DEPTH; i++) {
        TEST_ASSERT_TRUE(svc_eth_test_push_raw((uint32_t)SVC_ETH_REQ_SET_ROLE, 0xE000u + i));
    }
    /* WP5-06: 4 SET_ROLE x 8 MDIO ops + link poll would exceed 32 without the budget. */
    mdio_calls_reset();
    (void)svc_eth_step();
    TEST_ASSERT_TRUE(mdio_calls() > 0u);
    TEST_ASSERT_TRUE(mdio_calls() <= SVC_ETH_STEP_MDIO_BUDGET);
    mdio_calls_reset();
    (void)svc_eth_step();
    TEST_ASSERT_TRUE(mdio_calls() <= SVC_ETH_STEP_MDIO_BUDGET);
    TEST_ASSERT_EQUAL_UINT32(32u, SVC_ETH_STEP_MDIO_BUDGET);
}

static uint32_t s_step_calls;
static uint32_t s_calls_after_exhaust;
static void step_with_exhaust(void)
{
    if (s_step_calls == 0u) {
        s_step_calls++;
        mdio_calls_reset();
        m_exhaust_on_read = true;
        (void)svc_eth_step();
        m_exhaust_on_read = false;
        s_calls_after_exhaust = mdio_calls() - s_calls_at_exhaust;
    }
}

static uint32_t s_frozen_calls;
static void freeze_tick(void)
{
    s_frozen_calls++;
    osal_stub_set_tick_ms(1000u);
    if (s_frozen_calls == 1u) {
        /* stale response with a mismatched id, then nothing more */
        (void)svc_eth_test_post_response(0x1234u);
    }
}

static void test_wp5_budget_and_poll_limit(void)
{
    uint16_t v = 0u;
    svc_ready();
    /* Exhaust the budget from inside the MDIO model during a step, so the next
     * MDIO read in that step is refused by the budget wrapper. */
    /* WP5-06: queue a read, then run one step in which the first BSP MDIO read
     * exhausts the budget. No further BSP MDIO call may happen in that step and
     * the queued request must fail with MDIO_TIMEOUT. */
    svc_eth_test_pump_on_wait = false;
    s_step_calls = 0u;
    s_calls_after_exhaust = 0u;
    svc_eth_test_before_recv = step_with_exhaust;
    TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_MDIO_TIMEOUT, eth_if_phy_read_reg(2u, &v));
    svc_eth_test_before_recv = NULL;
    svc_eth_test_pump_on_wait = true;
    TEST_ASSERT_EQUAL_UINT32(1u, s_step_calls);
    TEST_ASSERT_TRUE(s_calls_at_exhaust > 0u);
    TEST_ASSERT_EQUAL_UINT32(0u, s_calls_after_exhaust);
    (void)svc_eth_step();
    TEST_ASSERT_EQUAL_INT(ETH_IF_OK, eth_if_phy_read_reg(2u, &v));

    /* Frozen tick: the bounded receive loop runs out of polls and times out. */
    svc_eth_test_pump_on_wait = false;
    s_frozen_calls = 0u;
    osal_stub_set_tick_ms(1000u);
    svc_eth_test_before_recv = freeze_tick;
    TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_MDIO_TIMEOUT, eth_if_phy_read_reg(2u, &v));
    svc_eth_test_before_recv = NULL;
    svc_eth_test_pump_on_wait = true;
    (void)svc_eth_step();
    TEST_ASSERT_EQUAL_INT(ETH_IF_OK, eth_if_phy_read_reg(2u, &v));
}


bool svc_eth_test_push_raw(uint32_t kind, uint32_t id);

/* ---------------- Bounded-loop rule (Lead systemic ruling) ---------------- */

/* drv_eth_mac.c mac_soft_reset(): polls < ETH_MAC_SWR_POLL_LIMIT (10000).
 * Failure: mac_soft_reset() false, eth_mac_configure() returns ETH_IF_ERR_BUS_ERROR
 * (design_note: soft reset, bounded poll ETH_MAC_SWR_POLL_LIMIT 10000). */
static void test_bounded_swr_poll_limit_minus_one_success(void)
{
    eth_mac_t mac;
    uint32_t before;

    eth_bsp_fake_reset();
    TEST_ASSERT_EQUAL_INT(ETH_IF_OK, eth_mac_init(&mac, eth_bsp_fake_if()));
    /* SWR clears on the 10000th DMAMR read. */
    eth_bsp_fake_swr_delay_reads = 9998u;
    before = eth_bsp_fake_dmamr_read_count;
    TEST_ASSERT_EQUAL_INT(ETH_IF_OK, eth_mac_configure(&mac));
    TEST_ASSERT_EQUAL_UINT32(10000u, eth_bsp_fake_dmamr_read_count - before);
}

static void test_bounded_swr_poll_never_clears(void)
{
    eth_mac_t mac;

    eth_bsp_fake_reset();
    TEST_ASSERT_EQUAL_INT(ETH_IF_OK, eth_mac_init(&mac, eth_bsp_fake_if()));
    eth_bsp_fake_swr_stuck = true;
    TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_BUS_ERROR, eth_mac_configure(&mac));
    eth_bsp_fake_swr_stuck = false;
    TEST_ASSERT_EQUAL_UINT32(10000u, eth_bsp_fake_dmamr_read_count);
}

/* svc_eth.c eth_if_get_snapshot(): tries < SVC_ETH_SNAPSHOT_MAX_TRIES (3).
 * Never stable: ETH_IF_ERR_BUS_ERROR (design_note: bounded seqlock-style retry). */
static uint32_t s_bl_copy_calls;

static void bl_tear_twice_then_stable(void)
{
    s_bl_copy_calls++;
    if (s_bl_copy_calls <= 2u) {
        svc_eth_test_publish();
    }
}

static void bl_tear_always_count(void)
{
    s_bl_copy_calls++;
    svc_eth_test_publish();
}

static void test_bounded_snapshot_limit_minus_one_success(void)
{
    eth_snapshot_t snap;

    svc_ready();
    s_bl_copy_calls = 0u;
    svc_eth_test_copy_hook = bl_tear_twice_then_stable;
    TEST_ASSERT_EQUAL_INT(ETH_IF_OK, eth_if_get_snapshot(&snap));
    svc_eth_test_copy_hook = NULL;
    TEST_ASSERT_EQUAL_UINT32(3u, s_bl_copy_calls);
}

static void test_bounded_snapshot_never_stable(void)
{
    eth_snapshot_t snap;

    svc_ready();
    s_bl_copy_calls = 0u;
    svc_eth_test_copy_hook = bl_tear_always_count;
    TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_BUS_ERROR, eth_if_get_snapshot(&snap));
    svc_eth_test_copy_hook = NULL;
    TEST_ASSERT_EQUAL_UINT32(3u, s_bl_copy_calls);
}

/* svc_eth.c client_request(): polls < SVC_ETH_RESPONSE_MAX_POLLS (300), and
 * (tick - start) >= SVC_ETH_REQUEST_TIMEOUT_MS (250). Timeout result:
 * ETH_IF_ERR_MDIO_TIMEOUT (design_note WP5-01). */
static uint32_t s_bl_recv_calls;
static uint32_t s_bl_reply_at; /* before_recv call on which the matching reply is posted; 0 = never */
static uint32_t s_bl_reply_id;

static void bl_frozen_reply(void)
{
    s_bl_recv_calls++;
    osal_stub_set_tick_ms(1000u);
    if ((s_bl_reply_at != 0u) && (s_bl_recv_calls == s_bl_reply_at)) {
        (void)svc_eth_test_post_response(s_bl_reply_id);
    }
}

static void test_bounded_response_poll_limit_minus_one_success(void)
{
    uint16_t v = 0u;

    svc_ready();
    svc_eth_test_pump_on_wait = false;
    svc_eth_test_set_next_id(40u);
    s_bl_reply_id = 41u;
    s_bl_reply_at = 300u;
    s_bl_recv_calls = 0u;
    osal_stub_set_tick_ms(1000u);
    svc_eth_test_before_recv = bl_frozen_reply;
    /* The injected reply carries ETH_IF_ERR_BUS_ERROR: proves the reply was taken. */
    TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_BUS_ERROR, eth_if_phy_read_reg(2u, &v));
    svc_eth_test_before_recv = NULL;
    svc_eth_test_pump_on_wait = true;
    TEST_ASSERT_EQUAL_UINT32(300u, s_bl_recv_calls);
    (void)svc_eth_step();
}

static void test_bounded_response_poll_never_arrives(void)
{
    uint16_t v = 0u;

    svc_ready();
    svc_eth_test_pump_on_wait = false;
    s_bl_reply_at = 0u;
    s_bl_recv_calls = 0u;
    osal_stub_set_tick_ms(1000u);
    svc_eth_test_before_recv = bl_frozen_reply;
    TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_MDIO_TIMEOUT, eth_if_phy_read_reg(2u, &v));
    svc_eth_test_before_recv = NULL;
    svc_eth_test_pump_on_wait = true;
    TEST_ASSERT_EQUAL_UINT32(300u, s_bl_recv_calls);
    (void)svc_eth_step();
}

/* Same loop, second bound: the elapsed-time check
 * (osal_tick_ms() - start) >= SVC_ETH_REQUEST_TIMEOUT_MS (250). With the tick
 * advancing 1 ms per 1 ms delay, the time bound ends the wait before the poll
 * bound does. */
static void bl_ticking_reply(void)
{
    s_bl_recv_calls++;
    if ((s_bl_reply_at != 0u) && (s_bl_recv_calls == s_bl_reply_at)) {
        (void)svc_eth_test_post_response(s_bl_reply_id);
    }
}

static void test_bounded_response_time_limit_minus_one_success(void)
{
    uint16_t v = 0u;

    svc_ready();
    svc_eth_test_pump_on_wait = false;
    svc_eth_test_set_next_id(40u);
    s_bl_reply_id = 41u;
    s_bl_reply_at = 251u; /* last receive attempt before the 250 ms check ends the wait */
    s_bl_recv_calls = 0u;
    osal_stub_set_tick_ms(1000u);
    svc_eth_test_before_recv = bl_ticking_reply;
    TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_BUS_ERROR, eth_if_phy_read_reg(2u, &v));
    svc_eth_test_before_recv = NULL;
    svc_eth_test_pump_on_wait = true;
    TEST_ASSERT_EQUAL_UINT32(251u, s_bl_recv_calls);
    (void)svc_eth_step();
}

static void test_bounded_response_time_never_arrives(void)
{
    uint16_t v = 0u;

    svc_ready();
    svc_eth_test_pump_on_wait = false;
    s_bl_reply_at = 0u;
    s_bl_recv_calls = 0u;
    osal_stub_set_tick_ms(1000u);
    svc_eth_test_before_recv = bl_ticking_reply;
    TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_MDIO_TIMEOUT, eth_if_phy_read_reg(2u, &v));
    svc_eth_test_before_recv = NULL;
    svc_eth_test_pump_on_wait = true;
    TEST_ASSERT_EQUAL_UINT32(251u, s_bl_recv_calls);
    (void)svc_eth_step();
}


/* WP5-L-01: one service step drains a FULL request queue (literal depth 4) in FIFO order.
 * Four READ_REG requests for distinct registers are queued through the client path with
 * eth_net not pumped, so each client call times out and leaves its request queued.
 * The MDIO read log of the following step shows which requests ran, and in which order. */
static void l01_push_fifth_on_first_read(void)
{
    /* Simulates a client queueing a 5th request while the step drains the full queue. */
    (void)svc_eth_test_push_raw((uint32_t)SVC_ETH_REQ_READ_REG, 0xF500u);
}

static uint32_t l01_count_logged(uint8_t reg)
{
    uint32_t n = 0u;
    for (uint32_t i = 0u; i < s_mdio_log_len; i++) {
        if (s_mdio_log[i] == reg) {
            n++;
        }
    }
    return n;
}

static void test_wp5_l01_full_request_queue_drained_in_order(void)
{
    static const uint8_t regs[4] = { 0x10u, 0x11u, 0x12u, 0x13u };
    uint16_t v = 0u;
    uint32_t seen = 0u;
    uint32_t k;

    TEST_ASSERT_EQUAL_UINT32(4u, SVC_ETH_REQUEST_QUEUE_DEPTH);
    svc_ready();
    svc_eth_test_pump_on_wait = false;
    for (k = 0u; k < 4u; k++) {
        TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_MDIO_TIMEOUT, eth_if_phy_read_reg(regs[k], &v));
    }
    /* Queue is full: a fifth request cannot be queued. */
    TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_BUS_ERROR, eth_if_phy_read_reg(0x14u, &v));

    s_mdio_log_len = 0u;
    s_mdio_log_on = true;
    TEST_ASSERT_EQUAL_INT(ETH_IF_OK, svc_eth_step());
    s_mdio_log_on = false;

    /* Count: each of the 4 queued registers was read exactly once in this step. */
    for (k = 0u; k < 4u; k++) {
        TEST_ASSERT_EQUAL_UINT32(1u, l01_count_logged(regs[k]));
    }
    TEST_ASSERT_EQUAL_UINT32(0u, l01_count_logged(0x14u));
    /* FIFO order: the logged reads of the queued registers appear as 0x10, 0x11, 0x12, 0x13. */
    for (k = 0u; k < s_mdio_log_len; k++) {
        if ((s_mdio_log[k] >= 0x10u) && (s_mdio_log[k] <= 0x13u)) {
            TEST_ASSERT_TRUE(seen < 4u);
            if (seen < 4u) {
                TEST_ASSERT_EQUAL_UINT8(regs[seen], s_mdio_log[k]);
            }
            seen++;
        }
    }
    TEST_ASSERT_EQUAL_UINT32(4u, seen);

    /* Drained: the next step reads none of them again, and the queue accepts 4 new requests. */
    s_mdio_log_len = 0u;
    s_mdio_log_on = true;
    TEST_ASSERT_EQUAL_INT(ETH_IF_OK, svc_eth_step());
    s_mdio_log_on = false;
    for (k = 0u; k < 4u; k++) {
        TEST_ASSERT_EQUAL_UINT32(0u, l01_count_logged(regs[k]));
    }
    svc_eth_test_pump_on_wait = true;
}

/* WP5-L-01 sibling: the per-step cap is the queue depth. A 5th request queued while the
 * step is draining (injected from the MDIO read of the first request) must wait for the
 * next step, so this step reads exactly the 4 requests that were queued at its start. */
static void test_wp5_l01_request_drain_capped_at_depth(void)
{
    static const uint8_t regs[4] = { 0x10u, 0x11u, 0x12u, 0x13u };
    uint16_t v = 0u;
    uint32_t k;

    svc_ready();
    svc_eth_test_pump_on_wait = false;
    for (k = 0u; k < 4u; k++) {
        TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_MDIO_TIMEOUT, eth_if_phy_read_reg(regs[k], &v));
    }
    eth_bsp_fake_mdio_read_hook_reg = 0x10u;
    eth_bsp_fake_mdio_read_hook = l01_push_fifth_on_first_read;

    s_mdio_log_len = 0u;
    s_mdio_log_on = true;
    TEST_ASSERT_EQUAL_INT(ETH_IF_OK, svc_eth_step());
    s_mdio_log_on = false;
    TEST_ASSERT_NULL(eth_bsp_fake_mdio_read_hook); /* the 5th request was queued mid-drain */
    for (k = 0u; k < 4u; k++) {
        TEST_ASSERT_EQUAL_UINT32(1u, l01_count_logged(regs[k]));
    }
    TEST_ASSERT_EQUAL_UINT32(0u, l01_count_logged(0x00u)); /* 5th request reads reg 0: not this step */

    /* The 5th request is served by the next step. */
    s_mdio_log_len = 0u;
    s_mdio_log_on = true;
    TEST_ASSERT_EQUAL_INT(ETH_IF_OK, svc_eth_step());
    s_mdio_log_on = false;
    TEST_ASSERT_EQUAL_UINT32(1u, l01_count_logged(0x00u));
    svc_eth_test_pump_on_wait = true;
}

/* Response drain (svc_eth.c drain_responses): a late response with a stale id is posted
 * by eth_net right after the drain's first receive (depth 1, the last allowed iteration).
 * The drain must leave it queued; the wait loop then receives it and discards it by id
 * mismatch. Observed without a queue counter: on the first wait poll the test tries to post
 * the matching reply. It fails only while the stale response still occupies the 1-deep
 * queue, so the client must time out. A drain that takes the injected response lets the
 * matching reply in, and the client returns ETH_IF_ERR_BUS_ERROR instead.
 * svc_eth_test_post_response() does not overwrite on full the way execute_request()
 * (svc_eth.c:306-310) does: it returns false when the 1-deep queue is full. It is used
 * here only as an occupancy probe. */
extern void (*svc_eth_test_after_drain_recv)(uint32_t recv_no);
static uint32_t s_rd_drain_calls;
static uint32_t s_rd_wait_calls;
static bool s_rd_reply_posted;

static void rd_post_late_after_first_recv(uint32_t recv_no)
{
    s_rd_drain_calls++;
    if (recv_no == 1u) {
        TEST_ASSERT_TRUE(svc_eth_test_post_response(0x1234u)); /* stale id, late response */
    }
}

static void rd_try_matching_reply(void)
{
    s_rd_wait_calls++;
    osal_stub_set_tick_ms(1000u);
    if (s_rd_wait_calls == 1u) {
        s_rd_reply_posted = svc_eth_test_post_response(s_bl_reply_id);
    }
}

static void test_response_drain_leaves_response_posted_during_drain(void)
{
    uint16_t v = 0u;

    TEST_ASSERT_EQUAL_UINT32(1u, SVC_ETH_RESPONSE_QUEUE_DEPTH);
    svc_ready();
    svc_eth_test_pump_on_wait = false;
    svc_eth_test_set_next_id(40u);
    s_bl_reply_id = 41u;
    /* One stale response queued before the request: the drain's first receive takes it. */
    TEST_ASSERT_TRUE(svc_eth_test_post_response(0x5A5Au));
    s_rd_drain_calls = 0u;
    s_rd_wait_calls = 0u;
    s_rd_reply_posted = true;
    osal_stub_set_tick_ms(1000u);
    svc_eth_test_after_drain_recv = rd_post_late_after_first_recv;
    svc_eth_test_before_recv = rd_try_matching_reply;
    TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_MDIO_TIMEOUT, eth_if_phy_read_reg(2u, &v));
    svc_eth_test_after_drain_recv = NULL;
    svc_eth_test_before_recv = NULL;
    svc_eth_test_pump_on_wait = true;
    TEST_ASSERT_EQUAL_UINT32(1u, s_rd_drain_calls);  /* one receive in the drain */
    TEST_ASSERT_FALSE(s_rd_reply_posted);            /* stale response still queued after the drain */
    TEST_ASSERT_EQUAL_UINT32(300u, s_rd_wait_calls); /* discarded by id mismatch, wait ran out */
    (void)svc_eth_step();
}

/* Limit case: no stale response queued. The drain's first receive finds the queue empty
 * and stops; a late stale response posted right after that receive stays queued too. */
static void rd_post_late_after_empty_recv(uint32_t recv_no)
{
    s_rd_drain_calls++;
    if (recv_no == 1u) {
        TEST_ASSERT_TRUE(svc_eth_test_post_response(0x1234u));
    }
}

static void test_response_drain_empty_queue_stops_at_first_receive(void)
{
    uint16_t v = 0u;

    svc_ready();
    svc_eth_test_pump_on_wait = false;
    svc_eth_test_set_next_id(40u);
    s_bl_reply_id = 41u;
    s_rd_drain_calls = 0u;
    s_rd_wait_calls = 0u;
    s_rd_reply_posted = true;
    osal_stub_set_tick_ms(1000u);
    svc_eth_test_after_drain_recv = rd_post_late_after_empty_recv;
    svc_eth_test_before_recv = rd_try_matching_reply;
    TEST_ASSERT_EQUAL_INT(ETH_IF_ERR_MDIO_TIMEOUT, eth_if_phy_read_reg(2u, &v));
    svc_eth_test_after_drain_recv = NULL;
    svc_eth_test_before_recv = NULL;
    svc_eth_test_pump_on_wait = true;
    TEST_ASSERT_EQUAL_UINT32(1u, s_rd_drain_calls);
    TEST_ASSERT_FALSE(s_rd_reply_posted);
    TEST_ASSERT_EQUAL_UINT32(300u, s_rd_wait_calls);
    (void)svc_eth_step();
}

int main(void)


{
    UNITY_BEGIN();
    RUN_TEST(test_init_param_checks);
    RUN_TEST(test_reset_timing);
    RUN_TEST(test_reset_tick_wrap);
    RUN_TEST(test_phy_id);
    RUN_TEST(test_clause22_and_timeouts);
    RUN_TEST(test_mmd_and_role);
    RUN_TEST(test_link_and_irq);
    RUN_TEST(test_mac);
    RUN_TEST(test_service_lifecycle);
    RUN_TEST(test_service_not_init_reads);
    RUN_TEST(test_reset_readback);
    RUN_TEST(test_mac_phase_b);
    RUN_TEST(test_service_phase_b);
    RUN_TEST(test_coverage_edges);
    RUN_TEST(test_wp5_01_late_response);
    RUN_TEST(test_wp5_02_int_during_misr);
    RUN_TEST(test_wp5_04_mdio_budget);
    RUN_TEST(test_wp5_budget_and_poll_limit);
    RUN_TEST(test_bounded_swr_poll_limit_minus_one_success);
    RUN_TEST(test_bounded_swr_poll_never_clears);
    RUN_TEST(test_bounded_snapshot_limit_minus_one_success);
    RUN_TEST(test_bounded_snapshot_never_stable);
    RUN_TEST(test_bounded_response_poll_limit_minus_one_success);
    RUN_TEST(test_bounded_response_poll_never_arrives);
    RUN_TEST(test_bounded_response_time_limit_minus_one_success);
    RUN_TEST(test_bounded_response_time_never_arrives);
    RUN_TEST(test_wp5_l01_full_request_queue_drained_in_order);
    RUN_TEST(test_wp5_l01_request_drain_capped_at_depth);
    RUN_TEST(test_response_drain_leaves_response_posted_during_drain);
    RUN_TEST(test_response_drain_empty_queue_stops_at_first_receive);
    return UNITY_END();
}
