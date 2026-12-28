#if (defined(KDI1_TEST_HOOKS) || defined(KDI1_PLATFORM_TEST_HOOKS) || defined(PLATFORM_IWDG_DEBUG_FREEZE)) && defined(BUILD_PROFILE_RELEASE)
#error "WP1-P2-06/WP4-14: Test/stub TU must not compile with BUILD_PROFILE_RELEASE + test hooks"
#endif
#include "unity.h"
#include "bsp_config.h"
#include "bsp_config_block.h"
#include "bsp_iwdg.h"
#include "bsp_mpu.h"
#include "bsp_mpu_tasks.h"
#include "bsp_pd2.h"
#include "bsp_pins.h"
#include "bsp_reset_reason.h"
#include "bsp_selftest.h"
#include "bsp_svc.h"
#include "bsp_rtos_port.h"
#include "bsp_barrier.h"
#include "app_init.h"
#include "app_init_deps.h"
#include "bsp_eth.h"
#include "bsp_vbat.h"
#include "bsp_verdict_q.h"
#include "ext_wdg_if.h"
#include "osal.h"
#include <string.h>

/* Internal test/binding hooks */
extern void bsp_svc_bind(const void *safety_ctrl_handle, const void *can_inv_handle,
                         bsp_gpio_regs_t *gpiod, bsp_iwdg_regs_t *iwdg);
extern void bsp_svc_set_active_caller(const void *caller_handle);
extern void bsp_verdict_q_test_corrupt_slot(uint32_t slot, uint32_t bad_pass_enc);
extern void bsp_snapshot_test_set_tear_count(uint32_t count);
extern void bsp_snapshot_test_force_odd_seq(bool odd);
extern void bsp_verdict_q_test_reset_counters(void);
extern uint32_t bsp_verdict_q_test_get_crit_entries(void);
extern uint32_t bsp_verdict_q_test_get_crit_exits(void);
extern uint32_t bsp_verdict_q_test_get_dmb_count(void);
extern uint32_t bsp_verdict_q_test_get_dmb_seq(uint32_t idx);
extern void bsp_selftest_test_inject_faults(bool cpu_fail, bool ram_fail);
extern void bsp_selftest_test_inject_ram_fail_at(bool enable, size_t idx);
extern uint32_t bsp_mpu_tasks_test_get_validated_mask(void);
extern void osal_bsp_tick_advance_ms(uint32_t delta_ms);
extern void osal_bsp_set_context(bool in_isr, bool privileged);
extern void osal_bsp_reset_prio6_guard(void);
typedef bool (*bsp_priv_query_fn_t)(void);
typedef void (*bsp_priv_trap_fn_t)(void);
extern void osal_bsp_set_scheduler_state(bool started, osal_task_handle_t current_task);
extern void osal_bsp_set_priv_hooks(bsp_priv_query_fn_t query_fn, bsp_priv_trap_fn_t trap_fn);
extern uint32_t osal_bsp_get_priv_trap_count(void);
extern uint32_t osal_bsp_get_crit_depth(void);
extern void bsp_priv_critical_enter(void);
extern void bsp_priv_critical_exit(void);

static bool     s_hook_priv_val   = true;
static uint32_t s_hook_trap_calls = 0u;
static bool     test_priv_query(void) { return s_hook_priv_val; }
static void     test_priv_trap(void)  { s_hook_trap_calls++; }
extern bool bsp_mpu_validate_task_region_set(bsp_task_id_t task_id,
                                             const bsp_mpu_region_t *regions,
                                             size_t count);

void setUp(void) { osal_bsp_reset_prio6_guard(); }
void tearDown(void) { }

/* --- 1. bsp_verdict_q: canonical pass_enc push/pop + corrupt storage + seqlock --- */
static void test_verdict_q_pass_enc_and_snapshot(void)
{
    bsp_verdict_q_init();

    supervision_verdict_t out;
    TEST_ASSERT_FALSE(bsp_verdict_q_pop(NULL));
    TEST_ASSERT_FALSE(bsp_verdict_q_pop(&out));
    TEST_ASSERT_FALSE(bsp_verdict_q_push(NULL));

    /* Reject non-canonical pass_enc on push (must NOT enqueue): 0, 1, 0xFFFFFFFF */
    const uint32_t bad_vals[3] = { 0x00000000u, 0x00000001u, 0xFFFFFFFFu };
    for (uint32_t i = 0u; i < 3u; i++) {
        supervision_verdict_t bad = { i + 1u, 10u, bad_vals[i], 0u, 0u };
        TEST_ASSERT_FALSE(bsp_verdict_q_push(&bad));
    }
    TEST_ASSERT_FALSE(bsp_verdict_q_pop(&out));

    /* Accept both canonical values (TRUE and FALSE) up to depth 4, reject 5th */
    supervision_verdict_t t_item = { 1u, 100u, SUPERVISION_PASS_ENC_TRUE,  0u, SUPERVISION_MASK_ETH_NET };
    supervision_verdict_t f_item = { 2u, 110u, SUPERVISION_PASS_ENC_FALSE, SUPERVISION_MASK_CAN_INV, 0u };
    bsp_verdict_q_test_reset_counters();
    TEST_ASSERT_TRUE(bsp_verdict_q_push(&t_item));
    /* WP1-P2-02: push executes inside PRIMASK critical section */
    TEST_ASSERT_EQUAL_UINT32(1u, bsp_verdict_q_test_get_crit_entries());
    TEST_ASSERT_EQUAL_UINT32(1u, bsp_verdict_q_test_get_crit_exits());
    TEST_ASSERT_TRUE(bsp_verdict_q_push(&f_item));
    TEST_ASSERT_TRUE(bsp_verdict_q_push(&t_item));
    TEST_ASSERT_TRUE(bsp_verdict_q_push(&f_item));
    TEST_ASSERT_FALSE(bsp_verdict_q_push(&t_item)); /* Full */

    bsp_verdict_q_test_reset_counters();
    TEST_ASSERT_TRUE(bsp_verdict_q_pop(&out));
    /* WP1-P2-02: pop executes inside PRIMASK critical section */
    TEST_ASSERT_EQUAL_UINT32(1u, bsp_verdict_q_test_get_crit_entries());
    TEST_ASSERT_EQUAL_UINT32(1u, bsp_verdict_q_test_get_crit_exits());
    TEST_ASSERT_EQUAL_HEX32(SUPERVISION_PASS_ENC_TRUE, out.pass_enc);
    TEST_ASSERT_EQUAL_HEX32(SUPERVISION_MASK_ETH_NET, out.degraded_qm_mask);
    TEST_ASSERT_TRUE(bsp_verdict_q_pop(&out));
    TEST_ASSERT_EQUAL_HEX32(SUPERVISION_PASS_ENC_FALSE, out.pass_enc);
    TEST_ASSERT_EQUAL_HEX32(SUPERVISION_MASK_CAN_INV, out.failed_safety_mask);

    /* Corrupt stored slot 2 and verify pop rejects it (RAM_SM_3) */
    bsp_verdict_q_test_corrupt_slot(2u, 0x12345678u);
    bsp_verdict_q_test_corrupt_slot(99u, 0x12345678u);
    TEST_ASSERT_FALSE(bsp_verdict_q_pop(&out));
    TEST_ASSERT_TRUE(bsp_verdict_q_pop(&out));
    TEST_ASSERT_EQUAL_HEX32(SUPERVISION_PASS_ENC_FALSE, out.pass_enc);

    /* Seqlock snapshot tests */
    bsp_snapshot_init();
    uint32_t src_val = 0xCAFEBABEu;
    uint32_t dst_val = 0u;
    TEST_ASSERT_FALSE(bsp_snapshot_write(NULL, sizeof(src_val)));
    TEST_ASSERT_FALSE(bsp_snapshot_write(&src_val, 0u));
    TEST_ASSERT_FALSE(bsp_snapshot_write(&src_val, BSP_SNAPSHOT_MAX_BYTES + 1u));
    TEST_ASSERT_FALSE(bsp_snapshot_read(&dst_val, sizeof(dst_val), 2u)); /* len mismatch (0) */

    bsp_verdict_q_test_reset_counters();
    TEST_ASSERT_TRUE(bsp_snapshot_write(&src_val, sizeof(src_val)));
    /* WP1-P2-02: writer executes 2 DMBs while seq is odd */
    TEST_ASSERT_EQUAL_UINT32(2u, bsp_verdict_q_test_get_dmb_count());
    TEST_ASSERT_EQUAL_UINT32(1u, bsp_verdict_q_test_get_dmb_seq(0u) & 1u);
    TEST_ASSERT_EQUAL_UINT32(1u, bsp_verdict_q_test_get_dmb_seq(1u) & 1u);
    TEST_ASSERT_FALSE(bsp_snapshot_read(NULL, sizeof(dst_val), 2u));
    TEST_ASSERT_FALSE(bsp_snapshot_read(&dst_val, 0u, 2u));
    TEST_ASSERT_FALSE(bsp_snapshot_read(&dst_val, BSP_SNAPSHOT_MAX_BYTES + 1u, 2u));
    TEST_ASSERT_FALSE(bsp_snapshot_read(&dst_val, sizeof(dst_val), 0u));

    /* Clean read + WP1-P2-02: reader executes 2 DMBs while seq is even */
    bsp_verdict_q_test_reset_counters();
    TEST_ASSERT_TRUE(bsp_snapshot_read(&dst_val, sizeof(dst_val), 2u));
    TEST_ASSERT_EQUAL_UINT32(2u, bsp_verdict_q_test_get_dmb_count());
    TEST_ASSERT_EQUAL_UINT32(0u, bsp_verdict_q_test_get_dmb_seq(0u) & 1u);
    TEST_ASSERT_EQUAL_UINT32(0u, bsp_verdict_q_test_get_dmb_seq(1u) & 1u);
    TEST_ASSERT_EQUAL_UINT32(0u, bsp_verdict_q_test_get_dmb_seq(99u));
    for (uint32_t w = 0u; w < 5u; w++) { TEST_ASSERT_TRUE(bsp_snapshot_write(&src_val, sizeof(src_val))); }
    TEST_ASSERT_EQUAL_UINT32(0xCAFEBABEu, dst_val);

    /* Tear once then succeed on retry */
    bsp_snapshot_test_set_tear_count(1u);
    dst_val = 0u;
    TEST_ASSERT_TRUE(bsp_snapshot_read(&dst_val, sizeof(dst_val), 3u));
    TEST_ASSERT_EQUAL_UINT32(0xCAFEBABEu, dst_val);

    /* Exhaust retries + odd-seq busy writer branch */
    bsp_snapshot_test_set_tear_count(5u);
    TEST_ASSERT_FALSE(bsp_snapshot_read(&dst_val, sizeof(dst_val), 2u));
    bsp_snapshot_test_set_tear_count(0u);
    bsp_snapshot_test_force_odd_seq(true);
    TEST_ASSERT_FALSE(bsp_snapshot_read(&dst_val, sizeof(dst_val), 1u));
    bsp_snapshot_test_force_odd_seq(false);
}

/* --- 2. bsp_svc & bsp_pd2 (WP1-02 privileged readback, WP1-08 raw uint32_t id) --- */
static void test_svc_and_pd2(void)
{
    bsp_gpio_regs_t gpiod;
    bsp_iwdg_regs_t iwdg;
    int sc_tok = 1;
    int can_tok = 2;
    int other_tok = 3;

    (void)memset(&gpiod, 0, sizeof(gpiod));
    (void)memset(&iwdg, 0, sizeof(iwdg));
    gpiod.ODR = BSP_PIN_CAN_STB_BSRR_SET; /* Boot safe standby */

    /* Unbound gpiod/iwdg rejects */
    bsp_svc_bind(&sc_tok, &can_tok, NULL, NULL);
    TEST_ASSERT_EQUAL(BSP_SVC_ERR_CALLER, bsp_svc_dispatch(&sc_tok, BSP_SVC_ID_LV_OUTPUT_SET, 0u));
    TEST_ASSERT_EQUAL(BSP_SVC_ERR_CALLER, bsp_svc_dispatch(&sc_tok, BSP_SVC_ID_IWDG_REFRESH, 0u));
    TEST_ASSERT_EQUAL(BSP_SVC_ERR_CALLER, bsp_svc_dispatch(&can_tok, BSP_SVC_ID_PD2_CAN_STB, 1u));
    TEST_ASSERT_EQUAL(BSP_SVC_ERR_CALLER, bsp_svc_dispatch(&can_tok, BSP_SVC_ID_PD2_CAN_STB_GET, 0u));

    bsp_svc_bind(&sc_tok, &can_tok, &gpiod, &iwdg);

    /* LV_OUTPUT_SET: safety_ctrl only */
    TEST_ASSERT_EQUAL(BSP_SVC_ERR_CALLER, bsp_svc_dispatch(NULL, BSP_SVC_ID_LV_OUTPUT_SET, 1u));
    TEST_ASSERT_EQUAL(BSP_SVC_ERR_CALLER, bsp_svc_dispatch(&can_tok, BSP_SVC_ID_LV_OUTPUT_SET, 1u));
    TEST_ASSERT_EQUAL(BSP_SVC_ERR_BAD_ARG, bsp_svc_dispatch(&sc_tok, BSP_SVC_ID_LV_OUTPUT_SET, 2u));
    TEST_ASSERT_EQUAL(BSP_SVC_OK, bsp_svc_dispatch(&sc_tok, BSP_SVC_ID_LV_OUTPUT_SET, 1u));
    TEST_ASSERT_EQUAL_HEX32(0x00000008u, gpiod.BSRR);
    TEST_ASSERT_EQUAL(BSP_SVC_OK, bsp_svc_dispatch(&sc_tok, BSP_SVC_ID_LV_OUTPUT_SET, 0u));
    TEST_ASSERT_EQUAL_HEX32(BSP_PIN_LV_EN_BSRR_RST, gpiod.BSRR);

    /* IWDG_REFRESH: safety_ctrl only */
    TEST_ASSERT_EQUAL(BSP_SVC_ERR_CALLER, bsp_svc_dispatch(NULL, BSP_SVC_ID_IWDG_REFRESH, 0u));
    TEST_ASSERT_EQUAL(BSP_SVC_ERR_CALLER, bsp_svc_dispatch(&other_tok, BSP_SVC_ID_IWDG_REFRESH, 0u));
    TEST_ASSERT_EQUAL(BSP_SVC_OK, bsp_svc_dispatch(&sc_tok, BSP_SVC_ID_IWDG_REFRESH, 0u));
    TEST_ASSERT_EQUAL_HEX32(BSP_IWDG_KEY_RELOAD, iwdg.KR);

    /* PD2_CAN_STB & PD2_CAN_STB_GET (WP1-02): can_inv only */
    TEST_ASSERT_EQUAL(BSP_SVC_ERR_CALLER, bsp_svc_dispatch(NULL, BSP_SVC_ID_PD2_CAN_STB, 0u));
    TEST_ASSERT_EQUAL(BSP_SVC_ERR_CALLER, bsp_svc_dispatch(&sc_tok, BSP_SVC_ID_PD2_CAN_STB, 0u));
    TEST_ASSERT_EQUAL(BSP_SVC_ERR_BAD_ARG, bsp_svc_dispatch(&can_tok, BSP_SVC_ID_PD2_CAN_STB, 2u));
    TEST_ASSERT_EQUAL(BSP_SVC_ERR_CALLER, bsp_svc_dispatch(NULL, BSP_SVC_ID_PD2_CAN_STB_GET, 0u));
    TEST_ASSERT_EQUAL(BSP_SVC_ERR_CALLER, bsp_svc_dispatch(&sc_tok, BSP_SVC_ID_PD2_CAN_STB_GET, 0u));

    /* Active caller = can_inv: test bsp_pd2_set_standby + bsp_pd2_is_standby */
    bsp_svc_set_active_caller(&can_tok);
    TEST_ASSERT_TRUE(bsp_pd2_is_standby());
    TEST_ASSERT_TRUE(bsp_pd2_set_standby(false));
    TEST_ASSERT_FALSE(bsp_pd2_is_standby());
    TEST_ASSERT_TRUE(bsp_pd2_set_standby(true));
    TEST_ASSERT_TRUE(bsp_pd2_is_standby());

    /* Unauthorized caller fails safe (bsp_pd2_is_standby returns true = standby) */
    bsp_svc_set_active_caller(&other_tok);
    TEST_ASSERT_FALSE(bsp_pd2_set_standby(false));
    TEST_ASSERT_TRUE(bsp_pd2_is_standby());

    /* WP1-08: Raw untrusted unknown SVC ID */
    TEST_ASSERT_EQUAL(BSP_SVC_ERR_BAD_ID, bsp_svc_dispatch(&sc_tok, 0xFFu, 0u));
}

/* --- 3. bsp_iwdg --- */
static void test_iwdg_window_and_init(void)
{
    bsp_iwdg_window_t w;
    TEST_ASSERT_TRUE(bsp_iwdg_compute_window(BSP_IWDG_RLR_VAL, BSP_IWDG_PRESCALER_VAL,
                                             BSP_LSI_MIN_HZ, BSP_LSI_TYP_HZ, BSP_LSI_MAX_HZ,
                                             BSP_IWDG_CLOSED_WIN_TYP_MS, BSP_IWDG_REFRESH_CADENCE_MS, &w));
    TEST_ASSERT_EQUAL_UINT32(174u, w.winr);
    TEST_ASSERT_TRUE(w.closed_win_max_ms < BSP_IWDG_REFRESH_CADENCE_MS);
    TEST_ASSERT_TRUE(BSP_IWDG_REFRESH_CADENCE_MS < w.timeout_min_ms);

    /* Negative parameter checks for MCDC */
    TEST_ASSERT_FALSE(bsp_iwdg_compute_window(199u, 32u, 29400u, 32000u, 33600u, 25u, 50u, NULL));
    TEST_ASSERT_FALSE(bsp_iwdg_compute_window(0u,   32u, 29400u, 32000u, 33600u, 25u, 50u, &w));
    TEST_ASSERT_FALSE(bsp_iwdg_compute_window(5000u,32u, 29400u, 32000u, 33600u, 25u, 50u, &w));
    TEST_ASSERT_FALSE(bsp_iwdg_compute_window(199u, 0u,  29400u, 32000u, 33600u, 25u, 50u, &w));
    TEST_ASSERT_FALSE(bsp_iwdg_compute_window(199u, 32u, 0u,     32000u, 33600u, 25u, 50u, &w));
    TEST_ASSERT_FALSE(bsp_iwdg_compute_window(199u, 32u, 33000u, 32000u, 33600u, 25u, 50u, &w));
    TEST_ASSERT_FALSE(bsp_iwdg_compute_window(199u, 32u, 29400u, 34000u, 33600u, 25u, 50u, &w));
    TEST_ASSERT_FALSE(bsp_iwdg_compute_window(199u, 32u, 29400u, 32000u, 33600u, 0u,  50u, &w));
    TEST_ASSERT_FALSE(bsp_iwdg_compute_window(199u, 32u, 29400u, 32000u, 33600u, 50u, 50u, &w));
    /* closed_ticks == 0 */
    TEST_ASSERT_FALSE(bsp_iwdg_compute_window(199u, 256u, 29400u, 32000u, 33600u, 1u, 50u, &w));
    /* closed_ticks >= rlr */
    TEST_ASSERT_FALSE(bsp_iwdg_compute_window(10u,  32u,  29400u, 32000u, 33600u, 25u, 50u, &w));
    /* cw_max >= refresh_ms */
    TEST_ASSERT_FALSE(bsp_iwdg_compute_window(199u, 32u,  29400u, 32000u, 33600u, 25u, 26u, &w));
    /* refresh_ms >= to_min */
    TEST_ASSERT_FALSE(bsp_iwdg_compute_window(199u, 32u,  29400u, 32000u, 33600u, 25u, 195u, &w));

    /* Register init sequence & SR busy timeout */
    bsp_iwdg_regs_t regs;
    (void)memset(&regs, 0, sizeof(regs));
    TEST_ASSERT_TRUE(bsp_iwdg_init_regs(&regs, BSP_IWDG_PR_DIV32, BSP_IWDG_RLR_VAL, 174u));
    TEST_ASSERT_EQUAL_UINT32(BSP_IWDG_PR_DIV32, regs.PR);
    TEST_ASSERT_EQUAL_UINT32(BSP_IWDG_RLR_VAL, regs.RLR);
    TEST_ASSERT_EQUAL_UINT32(174u, regs.WINR);

    regs.SR = BSP_IWDG_SR_BUSY_Msk;
    TEST_ASSERT_FALSE(bsp_iwdg_init_regs(&regs, BSP_IWDG_PR_DIV32, BSP_IWDG_RLR_VAL, 174u));

    TEST_ASSERT_FALSE(bsp_iwdg_init_regs(NULL, 3u, 199u, 174u));
    TEST_ASSERT_FALSE(bsp_iwdg_init_regs(&regs, 8u, 199u, 174u));
    TEST_ASSERT_FALSE(bsp_iwdg_init_regs(&regs, 3u, 0u, 174u));
    TEST_ASSERT_FALSE(bsp_iwdg_init_regs(&regs, 3u, 5000u, 174u));
    TEST_ASSERT_FALSE(bsp_iwdg_init_regs(&regs, 3u, 199u, 199u));

    bsp_iwdg_refresh_regs(NULL);
    bsp_iwdg_refresh_regs(&regs);
    TEST_ASSERT_EQUAL_HEX32(BSP_IWDG_KEY_RELOAD, regs.KR);
}

/* --- 4. bsp_reset_reason --- */
static void test_reset_reason(void)
{
    volatile uint32_t rsr = BSP_RCC_RSR_IWDG1_Msk | BSP_RCC_RSR_POR_Msk;
    bsp_reset_reason_t out;

    TEST_ASSERT_FALSE(bsp_reset_reason_capture_regs(NULL, &out));
    TEST_ASSERT_TRUE(bsp_reset_reason_capture_regs(&rsr, &out));
    TEST_ASSERT_TRUE(out.iwdg1);
    TEST_ASSERT_TRUE(out.por);
    TEST_ASSERT_FALSE(out.sft);
    TEST_ASSERT_TRUE((rsr & BSP_RCC_RSR_RMVF_Msk) != 0u);

    rsr = BSP_RCC_RSR_WWDG1_Msk | BSP_RCC_RSR_SFT_Msk | BSP_RCC_RSR_BOR_Msk |
          BSP_RCC_RSR_PIN_Msk | BSP_RCC_RSR_LPWR_Msk | BSP_RCC_RSR_CPU_Msk;
    TEST_ASSERT_TRUE(bsp_reset_reason_capture_regs(&rsr, NULL));
    static const uint32_t rr_caller = 0x7777u;
    bsp_svc_set_active_caller(NULL);
    out = bsp_reset_reason_get();
    TEST_ASSERT_EQUAL_HEX32(0u, out.raw_rsr);
    bsp_svc_set_active_caller(&rr_caller);
    out = bsp_reset_reason_get();
    TEST_ASSERT_TRUE(out.wwdg1 && out.sft && out.bor && out.pin && out.lpwr && out.cpu);
    TEST_ASSERT_FALSE(out.iwdg1 || out.por);
}

/* --- 5. bsp_selftest & bsp_config_block (WP1-07 known-answer CRC vectors) --- */
static void test_selftest_and_config_block(void)
{
    /* IEEE 802.3 CRC-32 standard check vector: "123456789" -> 0xCBF43926 */
    const uint8_t vec[9] = { '1','2','3','4','5','6','7','8','9' };
    TEST_ASSERT_EQUAL_HEX32(0xCBF43926u, ~bsp_selftest_crc32_update(BSP_SELFTEST_CRC32_INIT, vec, sizeof(vec)));
    TEST_ASSERT_EQUAL_HEX32(BSP_SELFTEST_CRC32_INIT, bsp_selftest_crc32_update(BSP_SELFTEST_CRC32_INIT, NULL, 4u));
    TEST_ASSERT_EQUAL_HEX32(BSP_SELFTEST_CRC32_INIT, bsp_selftest_crc32_update(BSP_SELFTEST_CRC32_INIT, vec, 0u));

    TEST_ASSERT_TRUE(bsp_selftest_cpu_alu(0x13579BDFu));
    TEST_ASSERT_TRUE(bsp_selftest_flash_crc(vec, sizeof(vec), 0xCBF43926u));
    TEST_ASSERT_FALSE(bsp_selftest_flash_crc(vec, sizeof(vec), 0x11111111u));
    TEST_ASSERT_FALSE(bsp_selftest_flash_crc(NULL, 4u, 0u));
    TEST_ASSERT_FALSE(bsp_selftest_flash_crc(vec, 0u, 0u));

    uint32_t ram[4] = { 0x11223344u, 0x55667788u, 0x99AABBCCu, 0xDDEEFF00u };
    TEST_ASSERT_TRUE(bsp_selftest_ram_march_c(ram, 4u));
    TEST_ASSERT_EQUAL_HEX32(0x11223344u, ram[0]);
    TEST_ASSERT_FALSE(bsp_selftest_ram_march_c(NULL, 4u));
    TEST_ASSERT_FALSE(bsp_selftest_ram_march_c(ram, 0u));

    /* Clock cross-check: 25 MHz HSE, 32 kHz LSI -> 78125 HSE ticks per 100 LSI ticks */
    TEST_ASSERT_TRUE(bsp_selftest_clock_xcheck(78125u, 100u, 25000000u, 29400u, 33600u));
    TEST_ASSERT_FALSE(bsp_selftest_clock_xcheck(0u, 100u, 25000000u, 29400u, 33600u));
    TEST_ASSERT_FALSE(bsp_selftest_clock_xcheck(78125u, 0u, 25000000u, 29400u, 33600u));
    TEST_ASSERT_FALSE(bsp_selftest_clock_xcheck(78125u, 100u, 0u, 29400u, 33600u));
    TEST_ASSERT_FALSE(bsp_selftest_clock_xcheck(78125u, 100u, 25000000u, 0u, 33600u));
    TEST_ASSERT_FALSE(bsp_selftest_clock_xcheck(78125u, 100u, 25000000u, 35000u, 33600u));
    TEST_ASSERT_FALSE(bsp_selftest_clock_xcheck(100000u, 100u, 25000000u, 29400u, 33600u)); /* too low */
    TEST_ASSERT_FALSE(bsp_selftest_clock_xcheck(50000u, 100u, 25000000u, 29400u, 33600u));  /* too high */

    bsp_selftest_report_t rep;
    TEST_ASSERT_TRUE(bsp_selftest_run_startup(vec, sizeof(vec), 0xCBF43926u, ram, 4u, 78125u, 100u, &rep));
    TEST_ASSERT_TRUE(rep.all_passed && bsp_selftest_startup_passed());
    TEST_ASSERT_FALSE(bsp_selftest_run_startup(vec, sizeof(vec), 0x0u, ram, 4u, 78125u, 100u, NULL));
    TEST_ASSERT_FALSE(bsp_selftest_startup_passed());
    TEST_ASSERT_FALSE(bsp_selftest_run_startup(vec, sizeof(vec), 0xCBF43926u, NULL, 4u, 78125u, 100u, NULL));
    TEST_ASSERT_FALSE(bsp_selftest_run_startup(vec, sizeof(vec), 0xCBF43926u, ram, 4u, 50000u, 100u, NULL));

    /* Runtime incremental stepper */
    bsp_selftest_runtime_init(NULL, 9u, 0xCBF43926u, ram, 4u);
    TEST_ASSERT_EQUAL(BSP_ST_FAIL, bsp_selftest_runtime_step(4u, 2u));
    bsp_selftest_runtime_init(vec, 0u, 0xCBF43926u, ram, 4u);
    bsp_selftest_runtime_init(vec, 9u, 0xCBF43926u, NULL, 4u);
    bsp_selftest_runtime_init(vec, 9u, 0xCBF43926u, ram, 0u);

    bsp_selftest_runtime_init(vec, sizeof(vec), 0xCBF43926u, ram, 4u);
    TEST_ASSERT_EQUAL(BSP_ST_PENDING, bsp_selftest_runtime_get_status());
    TEST_ASSERT_EQUAL(BSP_ST_PENDING, bsp_selftest_runtime_step(5u, 2u));
    TEST_ASSERT_EQUAL(BSP_ST_PASS,    bsp_selftest_runtime_step(5u, 2u));

    /* Flash finishes before RAM, and RAM finishes before Flash */
    bsp_selftest_runtime_init(vec, sizeof(vec), 0xCBF43926u, ram, 4u);
    TEST_ASSERT_EQUAL(BSP_ST_PENDING, bsp_selftest_runtime_step(9u, 2u));
    TEST_ASSERT_EQUAL(BSP_ST_PASS,    bsp_selftest_runtime_step(9u, 2u));
    bsp_selftest_runtime_init(vec, sizeof(vec), 0xCBF43926u, ram, 4u);
    TEST_ASSERT_EQUAL(BSP_ST_PENDING, bsp_selftest_runtime_step(4u, 4u));
    TEST_ASSERT_EQUAL(BSP_ST_PASS,    bsp_selftest_runtime_step(5u, 4u));

    /* Fault-injected CPU ALU & RAM March C- failures */
    bsp_selftest_test_inject_faults(true, false);
    TEST_ASSERT_FALSE(bsp_selftest_run_startup(vec, sizeof(vec), 0xCBF43926u, ram, 4u, 78125u, 100u, NULL));
    bsp_selftest_test_inject_faults(false, true);
    TEST_ASSERT_FALSE(bsp_selftest_ram_march_c(ram, 4u));
    bsp_selftest_test_inject_ram_fail_at(true, 3u);
    TEST_ASSERT_FALSE(bsp_selftest_ram_march_c(ram, 4u));
    /* Plain-Unity kill for L15 (+1 and <= mutants): fault at idx 4 must NOT trigger when word_count == 4u */
    uint32_t ram5[5] = { 0x11u, 0x22u, 0x33u, 0x44u, 0x55u };
    bsp_selftest_test_inject_ram_fail_at(true, 4u);
    TEST_ASSERT_TRUE(bsp_selftest_ram_march_c(ram5, 4u));
    bsp_selftest_test_inject_faults(false, false);

    /* Bad CRC latches FAIL */
    bsp_selftest_runtime_init(vec, sizeof(vec), 0x11111111u, ram, 4u);
    TEST_ASSERT_EQUAL(BSP_ST_FAIL, bsp_selftest_runtime_step(9u, 4u));
    TEST_ASSERT_EQUAL(BSP_ST_FAIL, bsp_selftest_runtime_step(9u, 4u));

    /* Zero chunk fails */
    bsp_selftest_runtime_init(vec, sizeof(vec), 0xCBF43926u, ram, 4u);
    TEST_ASSERT_EQUAL(BSP_ST_FAIL, bsp_selftest_runtime_step(0u, 2u));
    bsp_selftest_runtime_init(vec, sizeof(vec), 0xCBF43926u, ram, 4u);
    TEST_ASSERT_EQUAL(BSP_ST_FAIL, bsp_selftest_runtime_step(2u, 0u));

    /* WP1-07: Flash Config Block nominal default CRC == 0x83B2FEF1 */
    bsp_flash_cfg_block_t def_blk;
    bsp_flash_cfg_block_t loaded;
    bsp_config_block_default(NULL);
    bsp_config_block_default(&def_blk);
    TEST_ASSERT_EQUAL_HEX32(0x83B2FEF1u, def_blk.crc32);
    TEST_ASSERT_EQUAL_HEX32(0u, bsp_config_block_crc32(NULL));
    TEST_ASSERT_TRUE(bsp_config_block_validate(&def_blk));
    TEST_ASSERT_FALSE(bsp_config_block_validate(NULL));

    /* Valid load */
    TEST_ASSERT_TRUE(bsp_config_block_load(&def_blk, &loaded));
    TEST_ASSERT_EQUAL_HEX32(0x83B2FEF1u, loaded.crc32);
    TEST_ASSERT_FALSE(bsp_config_block_load(&def_blk, NULL));

    /* Corrupt magic/version/CRC falls back to nominal default */
    bsp_flash_cfg_block_t bad_blk = def_blk;
    bad_blk.magic = 0xDEADBEEFu;
    TEST_ASSERT_FALSE(bsp_config_block_load(&bad_blk, &loaded));
    TEST_ASSERT_EQUAL_HEX32(BSP_FLASH_CFG_MAGIC, loaded.magic);

    bad_blk = def_blk;
    bad_blk.version = 99u;
    TEST_ASSERT_FALSE(bsp_config_block_validate(&bad_blk));

    bad_blk = def_blk;
    bad_blk.crc32 ^= 1u;
    TEST_ASSERT_FALSE(bsp_config_block_load(&bad_blk, &loaded));
    TEST_ASSERT_EQUAL_HEX32(0x83B2FEF1u, loaded.crc32);

    TEST_ASSERT_FALSE(bsp_config_block_load(NULL, &loaded));
}

/* --- 6. bsp_mpu_tasks (AC-W1-02 AXI sub-regions & isolation) --- */
static void test_mpu_tasks_axi_subregions(void)
{
    size_t n = 0u;
    TEST_ASSERT_NULL(bsp_mpu_get_task_regions(BSP_TASK_ID_COUNT, &n));
    TEST_ASSERT_NOT_NULL(bsp_mpu_get_task_regions(BSP_TASK_ID_SAFETY_CTRL, NULL));
    TEST_ASSERT_TRUE(bsp_mpu_validate_all_task_regions());
    TEST_ASSERT_EQUAL_HEX32(0x1Fu, bsp_mpu_tasks_test_get_validated_mask());

    /* L-26 R3: Per-task configurable regions live in R0..R10 (stack is kernel-owned R11) */
    size_t eth_n = 0u;
    const bsp_mpu_region_t *eth_r = bsp_mpu_get_task_regions(BSP_TASK_ID_ETH_NET, &eth_n);
    TEST_ASSERT_EQUAL_UINT32(1u, (uint32_t)eth_n);
    TEST_ASSERT_EQUAL_UINT8(0u, eth_r[0].region_num);
    TEST_ASSERT_EQUAL_HEX32(0x24000000u, eth_r[0].base_addr);
    TEST_ASSERT_EQUAL_UINT8(BSP_MPU_SIZE_32KB, eth_r[0].size_enc);

    size_t svc_n = 0u;
    const bsp_mpu_region_t *svc_r = bsp_mpu_get_task_regions(BSP_TASK_ID_SERVICE, &svc_n);
    TEST_ASSERT_EQUAL_UINT32(4u, (uint32_t)svc_n);
    TEST_ASSERT_EQUAL_HEX32(0x24008000u, svc_r[0].base_addr);
    TEST_ASSERT_EQUAL_UINT8(BSP_MPU_SIZE_8KB, svc_r[0].size_enc);
    TEST_ASSERT_EQUAL_HEX32(0x40004400u, svc_r[1].base_addr);
    TEST_ASSERT_EQUAL_HEX32(0x38000000u, svc_r[3].base_addr);
    TEST_ASSERT_EQUAL_UINT8(BSP_MPU_SIZE_1KB, svc_r[3].size_enc);

    /* can_inv: R0 data, R1 FDCAN1 1 KB @ 0x4000A000, R2 snapshot RO, R3 TX MsgRAM 64 B @ 0x4000AD00 */
    size_t can_n = 0u;
    const bsp_mpu_region_t *can_r = bsp_mpu_get_task_regions(BSP_TASK_ID_CAN_INV, &can_n);
    TEST_ASSERT_EQUAL_UINT32(4u, (uint32_t)can_n);
    TEST_ASSERT_EQUAL_UINT8(1u, can_r[1].region_num);
    TEST_ASSERT_EQUAL_HEX32(0x4000A000u, can_r[1].base_addr);
    TEST_ASSERT_EQUAL_UINT8(BSP_MPU_SIZE_1KB, can_r[1].size_enc);
    TEST_ASSERT_EQUAL_UINT8(3u, can_r[3].region_num);
    TEST_ASSERT_EQUAL_HEX32(0x4000AD00u, can_r[3].base_addr);
    TEST_ASSERT_EQUAL_UINT8(BSP_MPU_SIZE_64B, can_r[3].size_enc);

    /* monitor: R3 is .kdi1_vbat_state (512 B @ 0x20009C00, monitor-only) */
    size_t mon_n = 0u;
    const bsp_mpu_region_t *mon_r = bsp_mpu_get_task_regions(BSP_TASK_ID_MONITOR, &mon_n);
    TEST_ASSERT_EQUAL_UINT32(4u, (uint32_t)mon_n);
    TEST_ASSERT_EQUAL_UINT8(3u, mon_r[3].region_num);
    TEST_ASSERT_EQUAL_HEX32(0x20009C00u, mon_r[3].base_addr);
    TEST_ASSERT_EQUAL_UINT8(BSP_MPU_SIZE_512B, mon_r[3].size_enc);

    /* FreeRTOS MemoryRegion_t export helper (R3) */
    bsp_mpu_freertos_region_t fr_regs[BSP_MPU_TASK_SLOT_COUNT];
    TEST_ASSERT_EQUAL_UINT32(0u, (uint32_t)bsp_mpu_fill_freertos_regions(BSP_TASK_ID_COUNT, fr_regs, BSP_MPU_TASK_SLOT_COUNT));
    TEST_ASSERT_EQUAL_UINT32(0u, (uint32_t)bsp_mpu_fill_freertos_regions(BSP_TASK_ID_CAN_INV, NULL, BSP_MPU_TASK_SLOT_COUNT));
    TEST_ASSERT_EQUAL_UINT32(0u, (uint32_t)bsp_mpu_fill_freertos_regions(BSP_TASK_ID_CAN_INV, fr_regs, 2u));
    (void)memset(fr_regs, 0xAA, sizeof(fr_regs));
    TEST_ASSERT_EQUAL_UINT32(4u, (uint32_t)bsp_mpu_fill_freertos_regions(BSP_TASK_ID_CAN_INV, fr_regs, BSP_MPU_TASK_SLOT_COUNT));
    TEST_ASSERT_EQUAL_HEX32(0x4000A000u, (uint32_t)(uintptr_t)fr_regs[1].pvBaseAddress);
    TEST_ASSERT_EQUAL_UINT32(1024u, fr_regs[1].ulLengthInBytes);
    TEST_ASSERT_EQUAL_HEX32(0x4000AD00u, (uint32_t)(uintptr_t)fr_regs[3].pvBaseAddress);
    TEST_ASSERT_EQUAL_UINT32(64u, fr_regs[3].ulLengthInBytes);
    TEST_ASSERT_NULL(fr_regs[BSP_MPU_TASK_SLOT_COUNT - 1u].pvBaseAddress);
    TEST_ASSERT_EQUAL_UINT32(0u, fr_regs[BSP_MPU_TASK_SLOT_COUNT - 1u].ulLengthInBytes);
    TEST_ASSERT_EQUAL_UINT32(0u, fr_regs[BSP_MPU_TASK_SLOT_COUNT - 1u].ulParameters);
    /* Plain-Unity kill for L11/L12 (+1 and <= mutants): call with max_entries=4u on 5-slot buffer, verify slot [4] sentinel untouched */
    bsp_mpu_freertos_region_t fr_sent[BSP_MPU_TASK_SLOT_COUNT];
    (void)memset(fr_sent, 0xAA, sizeof(fr_sent));
    TEST_ASSERT_EQUAL_UINT32(4u, (uint32_t)bsp_mpu_fill_freertos_regions(BSP_TASK_ID_CAN_INV, fr_sent, 4u));
    TEST_ASSERT_EQUAL_HEX32(0xAAAAAAAAu, fr_sent[4].ulLengthInBytes);
    TEST_ASSERT_NULL(fr_regs[4].pvBaseAddress);
    TEST_ASSERT_EQUAL_UINT32(0u, fr_regs[4].ulLengthInBytes);

    /* Negative validator checks */
    bsp_mpu_region_t bad[BSP_MPU_TASK_SLOT_COUNT];
    (void)memcpy(bad, eth_r, eth_n * sizeof(bsp_mpu_region_t));

    TEST_ASSERT_FALSE(bsp_mpu_validate_task_region_set(BSP_TASK_ID_ETH_NET, NULL, 1u));
    TEST_ASSERT_FALSE(bsp_mpu_validate_task_region_set(BSP_TASK_ID_ETH_NET, bad, 0u));
    TEST_ASSERT_FALSE(bsp_mpu_validate_task_region_set(BSP_TASK_ID_ETH_NET, bad, BSP_MPU_TASK_SLOT_COUNT + 1u));
    TEST_ASSERT_FALSE(bsp_mpu_validate_task_region_set(BSP_TASK_ID_COUNT, bad, 1u));

    bad[0].region_num = 5u; /* Non-sequential / wrong slot */
    TEST_ASSERT_FALSE(bsp_mpu_validate_task_region_set(BSP_TASK_ID_ETH_NET, bad, eth_n));
    (void)memcpy(bad, eth_r, eth_n * sizeof(bsp_mpu_region_t));

    bad[0].base_addr = 0x24000010u; /* Unaligned */
    TEST_ASSERT_FALSE(bsp_mpu_validate_task_region_set(BSP_TASK_ID_ETH_NET, bad, eth_n));
    (void)memcpy(bad, eth_r, eth_n * sizeof(bsp_mpu_region_t));

    bad[0].xn = 0u; /* Executable data forbidden */
    TEST_ASSERT_FALSE(bsp_mpu_validate_task_region_set(BSP_TASK_ID_ETH_NET, bad, eth_n));
    (void)memcpy(bad, eth_r, eth_n * sizeof(bsp_mpu_region_t));

    /* Privileged HW overlaps: GPIOD, IWDG1, RCC, FDCAN2/CCU/RX-RAM, FDCAN3 */
    bad[0].base_addr = 0x58020C00u; bad[0].size_enc = BSP_MPU_SIZE_1KB;
    TEST_ASSERT_FALSE(bsp_mpu_validate_task_region_set(BSP_TASK_ID_ETH_NET, bad, eth_n));
    bad[0].base_addr = 0x58004800u; bad[0].size_enc = BSP_MPU_SIZE_1KB;
    TEST_ASSERT_FALSE(bsp_mpu_validate_task_region_set(BSP_TASK_ID_ETH_NET, bad, eth_n));
    bad[0].base_addr = 0x58024400u; bad[0].size_enc = BSP_MPU_SIZE_1KB;
    TEST_ASSERT_FALSE(bsp_mpu_validate_task_region_set(BSP_TASK_ID_ETH_NET, bad, eth_n));
    bad[0].base_addr = 0x4000D400u; bad[0].size_enc = BSP_MPU_SIZE_1KB;
    TEST_ASSERT_FALSE(bsp_mpu_validate_task_region_set(BSP_TASK_ID_ETH_NET, bad, eth_n));
    /* Privileged RAM (R15) & FLASH_CFG overlaps */
    bad[0].base_addr = 0x20003C00u; bad[0].size_enc = BSP_MPU_SIZE_1KB;
    TEST_ASSERT_FALSE(bsp_mpu_validate_task_region_set(BSP_TASK_ID_ETH_NET, bad, eth_n));
    bad[0].base_addr = 0x080E0000u; bad[0].size_enc = BSP_MPU_SIZE_128KB;
    TEST_ASSERT_FALSE(bsp_mpu_validate_task_region_set(BSP_TASK_ID_ETH_NET, bad, eth_n));
    /* QM -> safety_ctrl_data / verdict_q / .kdi1_vbat_state */
    bad[0].base_addr = 0x20005000u; bad[0].size_enc = BSP_MPU_SIZE_2KB;
    TEST_ASSERT_FALSE(bsp_mpu_validate_task_region_set(BSP_TASK_ID_ETH_NET, bad, eth_n));
    bad[0].base_addr = 0x20009C00u; bad[0].size_enc = BSP_MPU_SIZE_512B;
    TEST_ASSERT_FALSE(bsp_mpu_validate_task_region_set(BSP_TASK_ID_ETH_NET, bad, eth_n));

    (void)memcpy(bad, svc_r, svc_n * sizeof(bsp_mpu_region_t));
    bad[0].base_addr = 0x20006600u; bad[0].size_enc = BSP_MPU_SIZE_512B;
    TEST_ASSERT_FALSE(bsp_mpu_validate_task_region_set(BSP_TASK_ID_SERVICE, bad, svc_n));

    /* can_inv negative: CAN CCU (0x4000A800) & RX MsgRAM (0x4000AC00) rejected */
    (void)memcpy(bad, can_r, can_n * sizeof(bsp_mpu_region_t));
    bad[3].base_addr = 0x4000A800u; bad[3].size_enc = BSP_MPU_SIZE_1KB;
    TEST_ASSERT_FALSE(bsp_mpu_validate_task_region_set(BSP_TASK_ID_CAN_INV, bad, can_n));
    bad[3].base_addr = 0x4000AC00u; bad[3].size_enc = BSP_MPU_SIZE_64B;
    TEST_ASSERT_FALSE(bsp_mpu_validate_task_region_set(BSP_TASK_ID_CAN_INV, bad, can_n));
}

/* --- 7. osal_freertos_mpu --- */
static void dummy_task(void *arg) { (void)arg; }

static void test_osal_static_primitives(void)
{
    osal_bsp_set_context(false, true);

    uint32_t stack[64];
    osal_task_storage_t tcb;
    osal_task_handle_t th = { NULL };
    osal_task_cfg_t tcfg = { "t", dummy_task, NULL, stack, &tcb, 64u, OSAL_PRIO_SAFETY_CTRL, false };
    TEST_ASSERT_EQUAL(OSAL_OK, osal_task_create_static(&tcfg, &th));
    TEST_ASSERT_NOT_NULL(th.impl);
    TEST_ASSERT_EQUAL(OSAL_ERR_PARAM, osal_task_create_static(NULL, &th));
    TEST_ASSERT_EQUAL(OSAL_ERR_PARAM, osal_task_create_static(&tcfg, NULL));
    tcfg.priority = 99u;
    TEST_ASSERT_EQUAL(OSAL_ERR_PARAM, osal_task_create_static(&tcfg, &th));
    tcfg.priority = OSAL_PRIO_SERVICE; tcfg.stack_words = 0u;
    TEST_ASSERT_EQUAL(OSAL_ERR_PARAM, osal_task_create_static(&tcfg, &th));
    tcfg.priority = OSAL_PRIO_SERVICE; tcfg.stack_words = 0u;
    TEST_ASSERT_EQUAL(OSAL_ERR_PARAM, osal_task_create_static(&tcfg, &th));
    tcfg.stack_words = 64u; tcfg.storage = NULL;
    TEST_ASSERT_EQUAL(OSAL_ERR_PARAM, osal_task_create_static(&tcfg, &th));
    tcfg.storage = &tcb; tcfg.stack_buf = NULL;
    TEST_ASSERT_EQUAL(OSAL_ERR_PARAM, osal_task_create_static(&tcfg, &th));
    tcfg.stack_buf = stack; tcfg.entry = NULL;
    TEST_ASSERT_EQUAL(OSAL_ERR_PARAM, osal_task_create_static(&tcfg, &th));
    tcfg.entry = dummy_task; tcfg.name = NULL;
    TEST_ASSERT_EQUAL(OSAL_ERR_PARAM, osal_task_create_static(&tcfg, &th));

    /* Delay & tick */
    uint32_t wake = osal_tick_ms();
    TEST_ASSERT_EQUAL(OSAL_OK, osal_delay_until_ms(&wake, 10u));
    osal_bsp_tick_advance_ms(20u);
    TEST_ASSERT_EQUAL(OSAL_OK, osal_delay_until_ms(&wake, 5u));
    /* Exact match target == s_tick_ms (diff == 0u) for 100% MCDC */
    uint32_t exact_wake = osal_tick_ms() - 5u;
    TEST_ASSERT_EQUAL(OSAL_OK, osal_delay_until_ms(&exact_wake, 5u));
    TEST_ASSERT_EQUAL(OSAL_ERR_PARAM, osal_delay_until_ms(NULL, 10u));
    TEST_ASSERT_EQUAL(OSAL_ERR_PARAM, osal_delay_until_ms(&wake, 0u));

    /* Queue */
    osal_queue_storage_t qst;
    uint8_t qbuf[8];
    osal_queue_handle_t qh = { NULL };
    uint32_t val = 0x12345678u;
    uint32_t rx = 0u;
    bool woken = true;
    TEST_ASSERT_EQUAL(OSAL_OK, osal_queue_create_static(&qst, qbuf, 2u, 4u, &qh));
    TEST_ASSERT_EQUAL(OSAL_ERR_PARAM, osal_queue_create_static(NULL, qbuf, 2u, 4u, &qh));
    TEST_ASSERT_EQUAL(OSAL_ERR_PARAM, osal_queue_create_static(&qst, NULL, 2u, 4u, &qh));
    TEST_ASSERT_EQUAL(OSAL_ERR_PARAM, osal_queue_create_static(&qst, qbuf, 2u, 4u, NULL));
    TEST_ASSERT_EQUAL(OSAL_ERR_PARAM, osal_queue_create_static(&qst, qbuf, 0u, 4u, &qh));
    TEST_ASSERT_EQUAL(OSAL_ERR_PARAM, osal_queue_create_static(&qst, qbuf, 2u, 0u, &qh));

    TEST_ASSERT_EQUAL(OSAL_ERR_EMPTY, osal_queue_recv(qh, &rx, 0u));
    TEST_ASSERT_EQUAL(OSAL_OK, osal_queue_send(qh, &val, 0u));
    TEST_ASSERT_EQUAL(OSAL_OK, osal_queue_send_from_isr(qh, &val, &woken));
    TEST_ASSERT_FALSE(woken);
    TEST_ASSERT_EQUAL(OSAL_ERR_FULL, osal_queue_send(qh, &val, 0u));
    TEST_ASSERT_EQUAL(OSAL_ERR_FULL, osal_queue_send_from_isr(qh, &val, NULL));
    TEST_ASSERT_EQUAL(OSAL_OK, osal_queue_recv(qh, &rx, 0u));
    TEST_ASSERT_EQUAL_HEX32(0x12345678u, rx);
    TEST_ASSERT_EQUAL(OSAL_OK, osal_queue_send_from_isr(qh, &val, NULL));

    osal_queue_handle_t null_q = { NULL };
    TEST_ASSERT_EQUAL(OSAL_ERR_PARAM, osal_queue_send(null_q, &val, 0u));
    TEST_ASSERT_EQUAL(OSAL_ERR_PARAM, osal_queue_send(qh, NULL, 0u));
    TEST_ASSERT_EQUAL(OSAL_ERR_PARAM, osal_queue_send_from_isr(null_q, &val, NULL));
    TEST_ASSERT_EQUAL(OSAL_ERR_PARAM, osal_queue_send_from_isr(qh, NULL, NULL));
    TEST_ASSERT_EQUAL(OSAL_ERR_PARAM, osal_queue_recv(null_q, &rx, 0u));
    TEST_ASSERT_EQUAL(OSAL_ERR_PARAM, osal_queue_recv(qh, NULL, 0u));

    /* Mutex */
    osal_mutex_storage_t mst;
    osal_mutex_handle_t mh = { NULL };
    osal_mutex_handle_t null_m = { NULL };
    TEST_ASSERT_EQUAL(OSAL_OK, osal_mutex_create_static(&mst, &mh));
    TEST_ASSERT_EQUAL(OSAL_ERR_PARAM, osal_mutex_create_static(NULL, &mh));
    TEST_ASSERT_EQUAL(OSAL_ERR_PARAM, osal_mutex_create_static(&mst, NULL));
    TEST_ASSERT_EQUAL(OSAL_OK, osal_mutex_lock(mh, 0u));
    TEST_ASSERT_EQUAL(OSAL_ERR_TIMEOUT, osal_mutex_lock(mh, 0u));
    TEST_ASSERT_EQUAL(OSAL_OK, osal_mutex_unlock(mh));
    TEST_ASSERT_EQUAL(OSAL_ERR_PARAM, osal_mutex_lock(null_m, 0u));
    TEST_ASSERT_EQUAL(OSAL_ERR_PARAM, osal_mutex_unlock(null_m));

    /* Semaphore */
    osal_sem_storage_t sst;
    osal_sem_handle_t sh = { NULL };
    osal_sem_handle_t null_s = { NULL };
    TEST_ASSERT_EQUAL(OSAL_OK, osal_sem_create_static(&sst, &sh));
    TEST_ASSERT_EQUAL(OSAL_ERR_PARAM, osal_sem_create_static(NULL, &sh));
    TEST_ASSERT_EQUAL(OSAL_ERR_PARAM, osal_sem_create_static(&sst, NULL));
    TEST_ASSERT_EQUAL(OSAL_ERR_TIMEOUT, osal_sem_take(sh, 0u));
    TEST_ASSERT_EQUAL(OSAL_OK, osal_sem_give(sh));
    TEST_ASSERT_EQUAL(OSAL_OK, osal_sem_take(sh, 0u));
    TEST_ASSERT_EQUAL(OSAL_OK, osal_sem_give_from_isr(sh, &woken));
    TEST_ASSERT_EQUAL(OSAL_OK, osal_sem_give_from_isr(sh, NULL));
    TEST_ASSERT_EQUAL(OSAL_ERR_PARAM, osal_sem_take(null_s, 0u));
    TEST_ASSERT_EQUAL(OSAL_ERR_PARAM, osal_sem_give(null_s));
    TEST_ASSERT_EQUAL(OSAL_ERR_PARAM, osal_sem_give_from_isr(null_s, NULL));

    /* Contracts v1.2: osal_scheduler_started() and osal_task_current() */
    osal_task_handle_t empty_h = { NULL };
    osal_bsp_set_scheduler_state(false, empty_h);
    TEST_ASSERT_FALSE(osal_scheduler_started());
    TEST_ASSERT_NULL(osal_task_current().impl);
    osal_bsp_set_scheduler_state(true, th);
    TEST_ASSERT_TRUE(osal_scheduler_started());
    TEST_ASSERT_EQUAL_PTR(th.impl, osal_task_current().impl);

    /* Privileged BSP-internal critical sections + unprivileged TRAP hook (Lead ask-dsi6ja) */
    osal_bsp_set_priv_hooks(NULL, NULL);
    osal_bsp_set_context(false, true);
    bsp_priv_critical_exit();
    bsp_priv_critical_enter();
    TEST_ASSERT_EQUAL_UINT32(1u, osal_bsp_get_crit_depth());
    bsp_priv_critical_exit();
    TEST_ASSERT_EQUAL_UINT32(0u, osal_bsp_get_crit_depth());

    /* Without trap callback: still increments trap count */
    osal_bsp_set_context(false, false);
    uint32_t before = osal_bsp_get_priv_trap_count();
    bsp_priv_critical_enter();
    TEST_ASSERT_EQUAL_UINT32(before + 1u, osal_bsp_get_priv_trap_count());

    /* With privilege-query hook + trap callback */
    s_hook_trap_calls = 0u;
    s_hook_priv_val   = true;
    osal_bsp_set_priv_hooks(test_priv_query, test_priv_trap);
    bsp_priv_critical_enter();
    bsp_priv_critical_exit();
    TEST_ASSERT_EQUAL_UINT32(0u, s_hook_trap_calls);

    s_hook_priv_val = false;
    bsp_priv_critical_enter();
    bsp_priv_critical_exit();
    TEST_ASSERT_EQUAL_UINT32(2u, s_hook_trap_calls);
    TEST_ASSERT_EQUAL_UINT32(before + 3u, osal_bsp_get_priv_trap_count());
    osal_bsp_set_priv_hooks(NULL, NULL);

    /* ISR-forbidden checks */
    osal_bsp_set_context(true, true);
    TEST_ASSERT_EQUAL(OSAL_ERR_ISR_FORBIDDEN, osal_task_create_static(&tcfg, &th));
    TEST_ASSERT_EQUAL(OSAL_ERR_ISR_FORBIDDEN, osal_delay_until_ms(&wake, 1u));
    TEST_ASSERT_EQUAL(OSAL_ERR_ISR_FORBIDDEN, osal_queue_create_static(&qst, qbuf, 2u, 4u, &qh));
    TEST_ASSERT_EQUAL(OSAL_ERR_ISR_FORBIDDEN, osal_queue_send(qh, &val, 0u));
    TEST_ASSERT_EQUAL(OSAL_ERR_ISR_FORBIDDEN, osal_queue_recv(qh, &rx, 0u));
    TEST_ASSERT_EQUAL(OSAL_ERR_ISR_FORBIDDEN, osal_mutex_create_static(&mst, &mh));
    TEST_ASSERT_EQUAL(OSAL_ERR_ISR_FORBIDDEN, osal_mutex_lock(mh, 0u));
    TEST_ASSERT_EQUAL(OSAL_ERR_ISR_FORBIDDEN, osal_mutex_unlock(mh));
    TEST_ASSERT_EQUAL(OSAL_ERR_ISR_FORBIDDEN, osal_sem_create_static(&sst, &sh));
    TEST_ASSERT_EQUAL(OSAL_ERR_ISR_FORBIDDEN, osal_sem_take(sh, 0u));
    TEST_ASSERT_EQUAL(OSAL_ERR_ISR_FORBIDDEN, osal_sem_give(sh));
    osal_bsp_set_context(false, true);
}

#if (KDI1_BOARD_REV_E != 0)
static void test_ext_wdg_rev_e(void)
{
    TEST_ASSERT_TRUE(ext_wdg_if_fault_active());
    ext_wdg_if_kick();
    TEST_ASSERT_TRUE(ext_wdg_if_init());
    TEST_ASSERT_FALSE(ext_wdg_if_fault_active());
    ext_wdg_if_kick();
}
#endif


/* -------------------------------------------------------------------------
 * 8. PE2..PE6 SVC Gateway (bsp_led_set / bsp_status_in_get) & Barriers (CI-703 / WP6-01)
 * ------------------------------------------------------------------------- */
extern void bsp_svc_bind_gpioe(const void *monitor_handle, bsp_gpio_regs_t *gpioe);

static void test_led_status_in_and_barrier(void)
{
    bsp_gpio_regs_t gpioe;
    memset(&gpioe, 0, sizeof(gpioe));
    static const uint32_t mon_tok = 0x1111u;
    static const uint32_t qm_tok  = 0x2222u;

    /* Unbound / NULL caller rejected */
    bsp_svc_bind_gpioe(&mon_tok, NULL);
    bsp_svc_set_active_caller(&mon_tok);
    TEST_ASSERT_EQUAL(BSP_SVC_ERR_CALLER, bsp_led_set(BSP_LED_HEARTBEAT, true));
    bool lvl = false;
    TEST_ASSERT_EQUAL(BSP_SVC_ERR_CALLER, bsp_status_in_get(BSP_STATUS_IN_EXT_GPIO_0, &lvl));

    bsp_svc_bind_gpioe(&mon_tok, &gpioe);
    bsp_svc_set_active_caller(NULL);
    TEST_ASSERT_EQUAL(BSP_SVC_ERR_CALLER, bsp_led_set(BSP_LED_HEARTBEAT, true));
    TEST_ASSERT_EQUAL(BSP_SVC_ERR_CALLER, bsp_status_in_get(BSP_STATUS_IN_EXT_GPIO_0, &lvl));
    TEST_ASSERT_EQUAL(BSP_SVC_ERR_CALLER, bsp_svc_dispatch(NULL, (uint32_t)BSP_SVC_ID_RESET_REASON_GET, 0u));

    /* Unauthorized non-monitor caller rejected for LED_SET */
    bsp_svc_set_active_caller(&qm_tok);
    TEST_ASSERT_EQUAL(BSP_SVC_ERR_CALLER, bsp_led_set(BSP_LED_HEARTBEAT, true));

    /* Monitor caller drives PE5 (HEARTBEAT) and PE6 (CAN_ACT) via atomic BSRR */
    bsp_svc_set_active_caller(&mon_tok);
    TEST_ASSERT_EQUAL(BSP_SVC_OK, bsp_led_set(BSP_LED_HEARTBEAT, true));
    TEST_ASSERT_EQUAL_HEX32(0x00000020u, gpioe.BSRR);
    TEST_ASSERT_EQUAL(BSP_SVC_OK, bsp_led_set(BSP_LED_HEARTBEAT, false));
    TEST_ASSERT_EQUAL_HEX32(0x00200000u, gpioe.BSRR);
    TEST_ASSERT_EQUAL(BSP_SVC_OK, bsp_led_set(BSP_LED_CAN_ACT, true));
    TEST_ASSERT_EQUAL_HEX32(0x00000040u, gpioe.BSRR);
    TEST_ASSERT_EQUAL(BSP_SVC_OK, bsp_led_set(BSP_LED_CAN_ACT, false));
    TEST_ASSERT_EQUAL_HEX32(0x00400000u, gpioe.BSRR);

    /* Invalid LED / arg rejected (WP1-08) */
    TEST_ASSERT_EQUAL(BSP_SVC_ERR_BAD_ARG, bsp_led_set((bsp_led_t)2u, true));
    TEST_ASSERT_EQUAL(BSP_SVC_ERR_BAD_ARG, bsp_svc_dispatch(&mon_tok, (uint32_t)BSP_SVC_ID_LED_SET, 4u));

    /* PE2..PE4 status input readback (read-only GPIOE->IDR, any registered task) */
    bsp_svc_set_active_caller(&qm_tok);
    gpioe.IDR = (1u << 2u) | (1u << 4u); /* PE2=HIGH, PE3=LOW, PE4=HIGH */
    TEST_ASSERT_EQUAL(BSP_SVC_OK, bsp_status_in_get(BSP_STATUS_IN_EXT_GPIO_0, &lvl));
    TEST_ASSERT_TRUE(lvl);
    TEST_ASSERT_EQUAL(BSP_SVC_OK, bsp_status_in_get(BSP_STATUS_IN_EXT_GPIO_1, &lvl));
    TEST_ASSERT_FALSE(lvl);
    TEST_ASSERT_EQUAL(BSP_SVC_OK, bsp_status_in_get(BSP_STATUS_IN_EXT_GPIO_2, &lvl));
    TEST_ASSERT_TRUE(lvl);

    /* Invalid pin / NULL pointer / raw arg rejected */
    TEST_ASSERT_EQUAL(BSP_SVC_ERR_BAD_ARG, bsp_status_in_get(BSP_STATUS_IN_EXT_GPIO_0, NULL));
    TEST_ASSERT_EQUAL(BSP_SVC_ERR_BAD_ARG, bsp_status_in_get((bsp_status_in_t)3u, &lvl));
    TEST_ASSERT_EQUAL(BSP_SVC_ERR_BAD_ARG, bsp_svc_dispatch(&qm_tok, (uint32_t)BSP_SVC_ID_STATUS_IN_GET, 3u));
    TEST_ASSERT_EQUAL(BSP_SVC_ERR_BAD_ARG, bsp_svc_read_u32(BSP_SVC_ID_RESET_REASON_GET, 0u, NULL));
    TEST_ASSERT_EQUAL(BSP_SVC_OK, bsp_svc_dispatch(&qm_tok, (uint32_t)BSP_SVC_ID_RESET_REASON_GET, 0u));

    /* Memory & instruction barrier helpers (WP6-01) */
    bsp_dmb();
    bsp_dsb();
    bsp_isb();
}

/* -------------------------------------------------------------------------
 * 9. Composition Root (src/app_init.c): Ordering & Fail-Safe Tests
 *    Reconciled WP2/WP4 prototypes + drv_fdcan_hw_init pre-scheduler ordering
 * ------------------------------------------------------------------------- */
extern void osal_bsp_set_task_create_fail_at(uint32_t call_num);

static uint32_t s_init_seq_step       = 0u;
static uint32_t s_safety_init_step    = 0u;
static uint32_t s_vbat_init_step      = 0u;
static uint32_t s_drv_adc_init_step   = 0u;
static uint32_t s_can_init_step       = 0u;
static bool     s_can_init_pre_sched  = false;
static uint32_t s_eth_init_step       = 0u;
static uint32_t s_svc_port_init_step  = 0u;
static uint32_t s_svc_cmds_reg_step   = 0u;
static uint32_t s_sup_init_step       = 0u;
static uint32_t s_reg_order[3];
static uint32_t s_bind_order[3];
static uint32_t s_seal_step           = 0u;
static uint32_t s_sched_start_step    = 0u;
static uint32_t s_sched_start_calls   = 0u;
static bool     s_fail_can_init       = false;
static bool     s_fail_sup_init       = false;
static int32_t  s_fail_reg_at         = -1;
static int32_t  s_fail_bind_at        = -1;
static bool     s_fail_seal           = false;
static int32_t  s_fail_sched          = 0;

static void reset_app_init_fakes(void)
{
    s_init_seq_step      = 0u;
    s_safety_init_step   = 0u;
    s_vbat_init_step     = 0u;
    s_drv_adc_init_step  = 0u;
    s_can_init_step      = 0u;
    s_can_init_pre_sched = false;
    s_eth_init_step      = 0u;
    s_svc_port_init_step = 0u;
    s_svc_cmds_reg_step  = 0u;
    s_sup_init_step      = 0u;
    s_seal_step          = 0u;
    s_sched_start_step   = 0u;
    s_sched_start_calls  = 0u;
    s_fail_can_init      = false;
    s_fail_sup_init      = false;
    s_fail_reg_at        = -1;
    s_fail_bind_at       = -1;
    s_fail_seal          = false;
    s_fail_sched         = 0;
    memset(s_reg_order, 0, sizeof(s_reg_order));
    memset(s_bind_order, 0, sizeof(s_bind_order));
    osal_task_handle_t empty_h = { NULL };
    osal_bsp_set_scheduler_state(false, empty_h);
    osal_bsp_set_task_create_fail_at(0u);
    osal_bsp_reset_prio6_guard();
}

void safety_ctrl_init(const void *cfg)
{
    (void)cfg;
    s_safety_init_step = ++s_init_seq_step;
}

bool vbat_init(const bsp_flash_cfg_block_t *cfg)
{
    (void)cfg;
    s_vbat_init_step = ++s_init_seq_step;
    return true;
}

bool drv_adc_init(void)
{
    s_drv_adc_init_step = ++s_init_seq_step;
    return true;
}

can_inv_status_t can_inv_init(const bsp_flash_cfg_block_t *cfg, bool cfg_crc_valid)
{
    (void)cfg; (void)cfg_crc_valid;
    s_can_init_step      = ++s_init_seq_step;
    s_can_init_pre_sched = !osal_scheduler_started();
    return s_fail_can_init ? CAN_INV_ERR_NOT_CONFIGURED : CAN_INV_OK;
}

eth_if_status_t svc_eth_init(const eth_bsp_if_t *bsp, uint8_t phy_addr)
{
    (void)bsp; (void)phy_addr;
    s_eth_init_step = ++s_init_seq_step;
    return ETH_IF_OK;
}

service_port_status_t service_port_init(uint32_t session_timeout_ms)
{
    (void)session_timeout_ms;
    s_svc_port_init_step = ++s_init_seq_step;
    return SERVICE_PORT_OK;
}

service_port_status_t service_cmds_register_all(void)
{
    s_svc_cmds_reg_step = ++s_init_seq_step;
    return SERVICE_PORT_OK;
}

supervision_status_t supervision_init(const void *cfg, uint32_t now_ms)
{
    (void)cfg; (void)now_ms;
    if (s_fail_sup_init) { return SUPERVISION_ERR_UNAUTHORIZED; }
    s_sup_init_step = ++s_init_seq_step;
    return SUPERVISION_OK;
}

supervision_status_t supervision_register_safety_task(supervision_safety_task_id_t task_id,
                                                      osal_task_handle_t owner_task,
                                                      supervision_handle_t *out_handle)
{
    if ((int32_t)task_id == s_fail_reg_at) { return SUPERVISION_ERR_UNAUTHORIZED; }
    if ((owner_task.impl == NULL) || (out_handle == NULL)) { return SUPERVISION_ERR_PARAM; }
    s_reg_order[(uint32_t)task_id] = ++s_init_seq_step;
    out_handle->slot_token = 0x5A00u + (uint32_t)task_id;
    return SUPERVISION_OK;
}

safety_bind_status_t safety_ctrl_bind_supervision_handle(supervision_handle_t h)
{
    if (s_fail_bind_at == 0) { return SAFETY_BIND_ERR_ALREADY_BOUND; }
    s_bind_order[0] = ++s_init_seq_step;
    return (h.slot_token == 0x5A00u) ? SAFETY_BIND_OK : SAFETY_BIND_ERR_INVALID_HANDLE;
}

can_inv_bind_status_t can_inv_bind_supervision_handle(const supervision_handle_t *h)
{
    if (s_fail_bind_at == 1) { return CAN_INV_BIND_ERR_ALREADY_BOUND; }
    if (h == NULL) { return CAN_INV_BIND_ERR_NULL; }
    s_bind_order[1] = ++s_init_seq_step;
    return (h->slot_token == 0x5A01u) ? CAN_INV_BIND_OK : CAN_INV_BIND_ERR_INVALID;
}

supervision_status_t supervision_bind_monitor_handle(const supervision_handle_t *h)
{
    if (s_fail_bind_at == 2) { return SUPERVISION_ERR_UNAUTHORIZED; }
    if (h == NULL) { return SUPERVISION_ERR_PARAM; }
    s_bind_order[2] = ++s_init_seq_step;
    return (h->slot_token == 0x5A02u) ? SUPERVISION_OK : SUPERVISION_ERR_PARAM;
}

void safety_ctrl_task(void *arg)         { (void)arg; }
void can_inv_task(void *arg)             { (void)arg; }
void supervision_monitor_task(void *arg) { (void)arg; }
void svc_eth_task(void *arg)             { (void)arg; }
void service_task_entry(void *arg)       { (void)arg; }

bool app_init_platform_seal_supervision_priv(void)
{
    if (s_fail_seal) { return false; }
    s_seal_step = ++s_init_seq_step;
    return true;
}

int32_t app_init_platform_start_scheduler(void)
{
    s_sched_start_calls++;
    s_sched_start_step = ++s_init_seq_step;
    return s_fail_sched;
}

static void test_app_init_composition_root(void)
{
    app_init_cfg_t cfg;
    memset(&cfg, 0, sizeof(cfg));
    cfg.service_timeout_ms = 30000u;

    /* 0. NULL cfg rejected */
    reset_app_init_fakes();
    TEST_ASSERT_EQUAL(APP_INIT_ERR_PARAM, app_init_run(NULL));
    TEST_ASSERT_EQUAL_UINT32(0u, s_sched_start_calls);

    /* 1. Nominal path: exact 16-step ordering across all 6 WPs -> reg -> bind -> seal -> scheduler */
    reset_app_init_fakes();
    TEST_ASSERT_EQUAL(APP_INIT_OK, app_init_run(&cfg));
    TEST_ASSERT_EQUAL_UINT32(1u,  s_sched_start_calls);
    TEST_ASSERT_EQUAL_UINT32(1u,  s_safety_init_step);
    TEST_ASSERT_EQUAL_UINT32(2u,  s_vbat_init_step);
    TEST_ASSERT_EQUAL_UINT32(3u,  s_drv_adc_init_step);
    TEST_ASSERT_EQUAL_UINT32(4u,  s_can_init_step);
    TEST_ASSERT_TRUE(s_can_init_pre_sched);
    TEST_ASSERT_EQUAL_UINT32(5u,  s_eth_init_step);
    TEST_ASSERT_EQUAL_UINT32(6u,  s_svc_port_init_step);
    TEST_ASSERT_EQUAL_UINT32(7u,  s_svc_cmds_reg_step);
    TEST_ASSERT_EQUAL_UINT32(8u,  s_sup_init_step);
    TEST_ASSERT_TRUE((s_reg_order[0] == 9u) && (s_reg_order[1] == 10u) && (s_reg_order[2] == 11u));
    TEST_ASSERT_TRUE((s_bind_order[0] == 12u) && (s_bind_order[1] == 13u) && (s_bind_order[2] == 14u));
    TEST_ASSERT_EQUAL_UINT32(15u, s_seal_step);
    TEST_ASSERT_EQUAL_UINT32(16u, s_sched_start_step);

    /* 2. Option A: can_inv_init failure does NOT block scheduler (CAN latched; safety stays SAFE_OFF) */
    reset_app_init_fakes();
    s_fail_can_init = true;
    TEST_ASSERT_EQUAL(APP_INIT_OK, app_init_run(&cfg));
    TEST_ASSERT_EQUAL_UINT32(1u, s_sched_start_calls);
    TEST_ASSERT_EQUAL_UINT32(4u, s_can_init_step);
    TEST_ASSERT_EQUAL_UINT32(15u, s_seal_step);
    TEST_ASSERT_EQUAL_UINT32(16u, s_sched_start_step);

    /* 3. Reject if scheduler already started */
    reset_app_init_fakes();
    osal_task_handle_t dummy_h = { (void *)&s_init_seq_step };
    osal_bsp_set_scheduler_state(true, dummy_h);
    TEST_ASSERT_EQUAL(APP_INIT_ERR_ALREADY_STARTED, app_init_run(&cfg));
    TEST_ASSERT_EQUAL_UINT32(0u, s_sched_start_calls);

    /* 4. supervision_init failure aborts before scheduler */
    reset_app_init_fakes();
    s_fail_sup_init = true;
    TEST_ASSERT_EQUAL(APP_INIT_ERR_SUPERVISION_INIT, app_init_run(&cfg));
    TEST_ASSERT_EQUAL_UINT32(0u, s_sched_start_calls);

    /* 5. Any task-create failure (1..5) aborts before scheduler */
    for (uint32_t k = 1u; k <= 5u; k++) {
        reset_app_init_fakes();
        osal_bsp_set_task_create_fail_at(k);
        TEST_ASSERT_EQUAL(APP_INIT_ERR_TASK_CREATE, app_init_run(&cfg));
        TEST_ASSERT_EQUAL_UINT32(0u, s_sched_start_calls);
    }

    /* 6. Any supervision_register_safety_task failure (0..2) aborts before scheduler */
    for (int32_t k = 0; k < 3; k++) {
        reset_app_init_fakes();
        s_fail_reg_at = k;
        TEST_ASSERT_EQUAL(APP_INIT_ERR_REGISTER, app_init_run(&cfg));
        TEST_ASSERT_EQUAL_UINT32(0u, s_sched_start_calls);
    }

    /* 7. Any handle-bind failure (0..2) aborts before scheduler */
    for (int32_t k = 0; k < 3; k++) {
        reset_app_init_fakes();
        s_fail_bind_at = k;
        TEST_ASSERT_EQUAL(APP_INIT_ERR_BIND, app_init_run(&cfg));
        TEST_ASSERT_EQUAL_UINT32(0u, s_sched_start_calls);
    }

    /* 8. WP1-P2-01: R9 seal failure aborts BEFORE scheduler start (SAFE_OFF) */
    reset_app_init_fakes();
    s_fail_seal = true;
    TEST_ASSERT_EQUAL(APP_INIT_ERR_MPU_SEAL, app_init_run(&cfg));
    TEST_ASSERT_EQUAL_UINT32(0u, s_sched_start_calls);

    /* 9. Scheduler start failure */
    reset_app_init_fakes();
    s_fail_sched = -1;
    TEST_ASSERT_EQUAL(APP_INIT_ERR_SCHEDULER, app_init_run(&cfg));
    TEST_ASSERT_EQUAL_UINT32(1u, s_sched_start_calls);
}

/* -------------------------------------------------------------------------
 * 10. Verdict Queue FAIL-Overwrite (AC-W7-03), Supervision SVC (ask-2zuzoa),
 *     and Privileged ETH BSP / IR-WP5-01..05 Tests
 * ------------------------------------------------------------------------- */
static uint32_t s_sup_safety_calls = 0u;
static uint32_t s_sup_qm_calls     = 0u;

static uint32_t fake_sup_safety(const void *caller, bool in_isr, uint32_t tok, uint32_t seq, uint32_t now)
{
    (void)caller; (void)in_isr; (void)tok; (void)seq; (void)now;
    s_sup_safety_calls++;
    return 0u;
}

static uint32_t fake_sup_qm(const void *caller, bool in_isr, uint32_t qm_id, uint32_t seq, uint32_t now)
{
    (void)caller; (void)in_isr; (void)qm_id; (void)seq; (void)now;
    s_sup_qm_calls++;
    return 0u;
}

static void test_verdict_q_fail_overwrite_and_sup_svc(void)
{
    /* AC-W7-03: 4 PASS then 1 FAIL -> FAIL present, oldest PASS (seq 1) dropped */
    bsp_verdict_q_init();
    for (uint32_t i = 1u; i <= 4u; i++) {
        supervision_verdict_t v = { i, i * 10u, SUPERVISION_PASS_ENC_TRUE, 0u, 0u };
        TEST_ASSERT_TRUE(bsp_verdict_q_push(&v));
    }
    /* PASS into full queue is dropped */
    supervision_verdict_t extra_pass = { 99u, 990u, SUPERVISION_PASS_ENC_TRUE, 0u, 0u };
    TEST_ASSERT_FALSE(bsp_verdict_q_push(&extra_pass));

    /* FAIL into full queue overwrites oldest PASS (seq 1) */
    supervision_verdict_t fail_v = { 5u, 50u, SUPERVISION_PASS_ENC_FALSE, SUPERVISION_MASK_CAN_INV, 0u };
    TEST_ASSERT_TRUE(bsp_verdict_q_push(&fail_v));

    supervision_verdict_t out;
    TEST_ASSERT_TRUE(bsp_verdict_q_pop(&out));
    TEST_ASSERT_EQUAL_UINT32(2u, out.sequence); /* oldest PASS (seq 1) was evicted */
    TEST_ASSERT_TRUE(bsp_verdict_q_pop(&out));
    TEST_ASSERT_EQUAL_UINT32(3u, out.sequence);
    TEST_ASSERT_TRUE(bsp_verdict_q_pop(&out));
    TEST_ASSERT_EQUAL_UINT32(4u, out.sequence);
    TEST_ASSERT_TRUE(bsp_verdict_q_pop(&out));
    TEST_ASSERT_EQUAL_UINT32(5u, out.sequence);
    TEST_ASSERT_EQUAL_HEX32(SUPERVISION_PASS_ENC_FALSE, out.pass_enc);

    /* FAIL into queue full of FAILs overwrites oldest FAIL (seq 10) */
    for (uint32_t i = 10u; i <= 13u; i++) {
        supervision_verdict_t fv = { i, i * 10u, SUPERVISION_PASS_ENC_FALSE, SUPERVISION_MASK_MONITOR, 0u };
        TEST_ASSERT_TRUE(bsp_verdict_q_push(&fv));
    }
    supervision_verdict_t fv_mask = { 14u, 140u, SUPERVISION_PASS_ENC_TRUE, SUPERVISION_MASK_SAFETY_CTRL, 0u };
    TEST_ASSERT_TRUE(bsp_verdict_q_push(&fv_mask));
    TEST_ASSERT_TRUE(bsp_verdict_q_pop(&out));
    TEST_ASSERT_EQUAL_UINT32(11u, out.sequence); /* seq 10 evicted */

    /* Supervision SVC dispatch & ISR rejection (ask-2zuzoa) */
    static const uint32_t caller_tok = 0x3333u;
    uint32_t sup_st = 99u;
    s_sup_safety_calls = 0u;
    s_sup_qm_calls = 0u;

    bsp_svc_bind_supervision(NULL, NULL);
    bsp_svc_set_active_caller(&caller_tok);
    bsp_svc_set_isr_context(false);
    TEST_ASSERT_EQUAL(BSP_SVC_ERR_CALLER, bsp_svc_supervision_checkin_safety(1u, 1u, 10u, &sup_st));
    TEST_ASSERT_EQUAL(BSP_SVC_ERR_CALLER, bsp_svc_supervision_checkin_qm(0u, 1u, 10u, &sup_st));

    bsp_svc_bind_supervision(fake_sup_safety, fake_sup_qm);
    bsp_svc_set_isr_context(true);
    TEST_ASSERT_EQUAL(BSP_SVC_ERR_CALLER, bsp_svc_supervision_checkin_safety(1u, 1u, 10u, &sup_st));
    TEST_ASSERT_EQUAL(BSP_SVC_ERR_CALLER, bsp_svc_supervision_checkin_qm(0u, 1u, 10u, &sup_st));

    bsp_svc_set_isr_context(false);
    bsp_svc_set_active_caller(NULL);
    TEST_ASSERT_EQUAL(BSP_SVC_ERR_CALLER, bsp_svc_supervision_checkin_safety(1u, 1u, 10u, &sup_st));
    TEST_ASSERT_EQUAL(BSP_SVC_ERR_CALLER, bsp_svc_supervision_checkin_qm(0u, 1u, 10u, &sup_st));

    bsp_svc_set_active_caller(&caller_tok);
    TEST_ASSERT_EQUAL(BSP_SVC_OK, bsp_svc_supervision_checkin_safety(0x5A00u, 1u, 10u, &sup_st));
    TEST_ASSERT_EQUAL(BSP_SVC_OK, bsp_svc_supervision_checkin_safety(0x5A00u, 2u, 20u, NULL));
    TEST_ASSERT_EQUAL(BSP_SVC_OK, bsp_svc_supervision_checkin_qm(0u, 1u, 10u, &sup_st));
    TEST_ASSERT_EQUAL(BSP_SVC_OK, bsp_svc_supervision_checkin_qm(1u, 2u, 20u, NULL));
    TEST_ASSERT_EQUAL_UINT32(2u, s_sup_safety_calls);
    TEST_ASSERT_EQUAL_UINT32(2u, s_sup_qm_calls);
}

static void test_eth_bsp_ir_wp5(void)
{
    /* IR-WP5-05: SYSCFG_PMCR EPIS=RMII while ETH clocks off, then enable ETH clocks */
    volatile uint32_t apb4 = 0u;
    volatile uint32_t pmcr = 0x00200000u; /* wrong initial EPIS */
    volatile uint32_t ahb1 = BSP_RCC_AHB1ENR_ETH_Msk;
    TEST_ASSERT_FALSE(bsp_eth_clocks_and_rmii_init_regs(NULL, &pmcr, &ahb1));
    TEST_ASSERT_FALSE(bsp_eth_clocks_and_rmii_init_regs(&apb4, NULL, &ahb1));
    TEST_ASSERT_FALSE(bsp_eth_clocks_and_rmii_init_regs(&apb4, &pmcr, NULL));
    TEST_ASSERT_TRUE(bsp_eth_clocks_and_rmii_init_regs(&apb4, &pmcr, &ahb1));
    TEST_ASSERT_EQUAL_HEX32(BSP_RCC_APB4ENR_SYSCFGEN, apb4 & BSP_RCC_APB4ENR_SYSCFGEN);
    TEST_ASSERT_EQUAL_HEX32(BSP_SYSCFG_PMCR_EPIS_RMII, pmcr & BSP_SYSCFG_PMCR_EPIS_Msk);
    TEST_ASSERT_EQUAL_HEX32(BSP_RCC_AHB1ENR_ETH_Msk, ahb1 & BSP_RCC_AHB1ENR_ETH_Msk);

    /* IR-WP5-01: eth_bsp_if_t SVC-backed hooks & SVC ID range checks */
    eth_bsp_if_t eth_if;
    TEST_ASSERT_FALSE(bsp_eth_get_if(NULL));
    TEST_ASSERT_TRUE(bsp_eth_get_if(&eth_if));

    static const uint32_t eth_tok   = 0xE740u;
    static const uint32_t other_tok = 0x9999u;
    volatile uint32_t mac_regs[0x500u];
    for (uint32_t i = 0u; i < 0x500u; i++) { mac_regs[i] = 0u; }
    bsp_gpio_regs_t gpiob;
    memset(&gpiob, 0, sizeof(gpiob));

    /* Out-of-range raw SVC IDs rejected */
    bsp_svc_bind_eth_caller(&eth_tok);
    bsp_svc_set_active_caller(&eth_tok);
    bsp_svc_set_isr_context(false);
    TEST_ASSERT_EQUAL(BSP_SVC_ERR_BAD_ID, bsp_svc_authorize_eth(0x1Fu));
    TEST_ASSERT_EQUAL(BSP_SVC_ERR_BAD_ID, bsp_svc_authorize_eth(0x2Au));
    TEST_ASSERT_EQUAL(BSP_SVC_OK, bsp_svc_authorize_eth((uint32_t)BSP_SVC_ID_ETH_MDIO_READ));

    /* Unauthorized / NULL / ISR callers rejected */
    bsp_svc_set_active_caller(&other_tok);
    TEST_ASSERT_EQUAL(BSP_SVC_ERR_CALLER, bsp_svc_authorize_eth((uint32_t)BSP_SVC_ID_ETH_MDIO_READ));
    bsp_svc_set_active_caller(NULL);
    TEST_ASSERT_EQUAL(BSP_SVC_ERR_CALLER, bsp_svc_authorize_eth((uint32_t)BSP_SVC_ID_ETH_MDIO_READ));
    bsp_svc_set_active_caller(&eth_tok);
    bsp_svc_set_isr_context(true);
    TEST_ASSERT_EQUAL(BSP_SVC_ERR_CALLER, bsp_svc_authorize_eth((uint32_t)BSP_SVC_ID_ETH_MDIO_READ));
    bsp_svc_set_isr_context(false);

    /* Unbound hardware rejected cleanly */
    bsp_eth_bind_hw(NULL, 0x500u, NULL);
    uint32_t dummy_mac = 0u;
    TEST_ASSERT_FALSE(eth_if.mac_read(0u, &dummy_mac));
    bsp_eth_bind_hw(NULL, 0u, NULL);
    uint16_t mdio_val = 0u;
    uint32_t mac_val  = 0u;
    TEST_ASSERT_FALSE(eth_if.mdio_read(0u, 0u, &mdio_val));
    TEST_ASSERT_FALSE(eth_if.mdio_write(0u, 0u, 0x1234u));
    TEST_ASSERT_FALSE(eth_if.mac_read(0u, &mac_val));
    TEST_ASSERT_FALSE(eth_if.mac_write(0u, 0x55u));
    eth_if.phy_reset_assert();
    eth_if.phy_reset_release();
    TEST_ASSERT_FALSE(eth_if.phy_reset_is_released());

    /* Bind hardware and exercise all hooks */
    bsp_eth_bind_hw(mac_regs, 0x500u, &gpiob);
    /* PB0 open-drain reset / release / readback (IR-WP5-04) */
    eth_if.phy_reset_assert();
    TEST_ASSERT_FALSE(eth_if.phy_reset_is_released());
    eth_if.phy_reset_release();
    TEST_ASSERT_TRUE(eth_if.phy_reset_is_released());

    /* MAC read/write + bad offset / alignment / NULL */
    TEST_ASSERT_TRUE(eth_if.mac_write(0x0000u, 0x12345678u));
    TEST_ASSERT_TRUE(eth_if.mac_read(0x0000u, &mac_val));
    TEST_ASSERT_EQUAL_HEX32(0x12345678u, mac_val);
    TEST_ASSERT_FALSE(eth_if.mac_read(0x0000u, NULL));
    TEST_ASSERT_FALSE(eth_if.mac_read(0x0002u, &mac_val));
    TEST_ASSERT_FALSE(eth_if.mac_read(BSP_ETH_MAC_REG_WINDOW_SIZE, &mac_val));
    TEST_ASSERT_FALSE(eth_if.mac_write(0x0002u, 0u));

    /* MDIO read/write nominal + busy timeout + invalid args */
    mac_regs[BSP_ETH_MACMDIODR_OFFSET >> 2u] = 0xBEEFu;
    /* Note: on host mock, MDIO write sets MB bit 0 -> clear MB before next op; test timeout path too */
    mac_regs[BSP_ETH_MACMDIOAR_OFFSET >> 2u] = BSP_ETH_MDIOAR_MB_Msk; /* stuck busy -> timeout */
    TEST_ASSERT_FALSE(eth_if.mdio_read(1u, 2u, &mdio_val));
    TEST_ASSERT_FALSE(eth_if.mdio_write(1u, 2u, 0x1111u));
    TEST_ASSERT_FALSE(eth_if.mdio_read(32u, 0u, &mdio_val));
    TEST_ASSERT_FALSE(eth_if.mdio_read(0u, 32u, &mdio_val));
    TEST_ASSERT_FALSE(eth_if.mdio_read(0u, 0u, NULL));
    TEST_ASSERT_FALSE(eth_if.mdio_write(32u, 0u, 0u));
    TEST_ASSERT_FALSE(eth_if.mdio_write(0u, 32u, 0u));

    /* Clock-tree derivation check: eth_hclk = 200 MHz -> CR[3:0] = 0b0100 -> MDC ~1.961 MHz */
    {
        const bsp_clock_cfg_t *clk = bsp_clock_get_kdi1_cfg();
        uint32_t sysclk_hz = ((clk->hse_hz / clk->divm1) * clk->divn1) / clk->divp1;
        uint32_t eth_hclk_hz = (sysclk_hz / clk->d1cpre_div) / clk->hpre_div;
        TEST_ASSERT_EQUAL_UINT32(BSP_ETH_HCLK_HZ, eth_hclk_hz);
        TEST_ASSERT_TRUE((BSP_ETH_MDC_HZ >= (ETH_BSP_MDC_MIN_KHZ * 1000u)) &&
                         (BSP_ETH_MDC_HZ <= BSP_ETH_MDC_MAX_HZ));
    }

    /* Nominal MDIO completion: verify ETH_MACMDIOAR CR[3:0] = 0b0100, PA, RDA, GOC, C45E=0 */
    mac_regs[0] = 0u;
    mac_regs[BSP_ETH_MACMDIOAR_OFFSET >> 2u] = 0u;
    TEST_ASSERT_TRUE(eth_if.mdio_read(1u, 2u, &mdio_val));
    TEST_ASSERT_EQUAL_HEX16(0xBEEFu, mdio_val);
    TEST_ASSERT_EQUAL_HEX32(BSP_ETH_MDIOAR_CR_200MHZ,
                            mac_regs[BSP_ETH_MACMDIOAR_OFFSET >> 2u] & BSP_ETH_MDIOAR_CR_Msk);
    TEST_ASSERT_EQUAL_HEX32(((1u << 21u) | (2u << 16u) | BSP_ETH_MDIOAR_CR_200MHZ | BSP_ETH_MDIOAR_GOC_READ),
                            mac_regs[BSP_ETH_MACMDIOAR_OFFSET >> 2u]);

    TEST_ASSERT_TRUE(eth_if.mdio_write(1u, 2u, 0xABCDu));
    TEST_ASSERT_EQUAL_HEX32(0xABCDu, mac_regs[BSP_ETH_MACMDIODR_OFFSET >> 2u]);
    TEST_ASSERT_EQUAL_HEX32(BSP_ETH_MDIOAR_CR_200MHZ,
                            mac_regs[BSP_ETH_MACMDIOAR_OFFSET >> 2u] & BSP_ETH_MDIOAR_CR_Msk);
    TEST_ASSERT_EQUAL_HEX32(((1u << 21u) | (2u << 16u) | BSP_ETH_MDIOAR_CR_200MHZ | BSP_ETH_MDIOAR_GOC_WRITE),
                            mac_regs[BSP_ETH_MACMDIOAR_OFFSET >> 2u]);

    /* Forced MDIO busy-wait timeout (> ETH_BSP_MDIO_OP_TIMEOUT_US): bounded false, out_val untouched */
    mdio_val = 0x5A5Au;
    mac_regs[0] = 0x80000000u; /* force completion timeout (MB stays set) */
    TEST_ASSERT_FALSE(eth_if.mdio_read(1u, 2u, &mdio_val));
    TEST_ASSERT_EQUAL_HEX16(0x5A5Au, mdio_val);
    TEST_ASSERT_EQUAL_HEX32(BSP_ETH_MDIOAR_CR_200MHZ | BSP_ETH_MDIOAR_MB_Msk,
                            mac_regs[BSP_ETH_MACMDIOAR_OFFSET >> 2u] & (BSP_ETH_MDIOAR_CR_Msk | BSP_ETH_MDIOAR_MB_Msk));
    mac_regs[BSP_ETH_MACMDIOAR_OFFSET >> 2u] = 0u;
    TEST_ASSERT_FALSE(eth_if.mdio_write(1u, 2u, 0xABCDu));
    TEST_ASSERT_EQUAL_HEX32(BSP_ETH_MDIOAR_CR_200MHZ | BSP_ETH_MDIOAR_MB_Msk,
                            mac_regs[BSP_ETH_MACMDIOAR_OFFSET >> 2u] & (BSP_ETH_MDIOAR_CR_Msk | BSP_ETH_MDIOAR_MB_Msk));
    mac_regs[0] = 0u;

    /* DMA descriptor read/write & bus addresses (SRAM1/2 0x30000000) */
    uint32_t dval = 0u, addr = 0u;
    TEST_ASSERT_TRUE(eth_if.dma_desc_write(ETH_BSP_RING_RX, 0u, 0u, 0xAA55AA55u));
    TEST_ASSERT_TRUE(eth_if.dma_desc_read(ETH_BSP_RING_RX, 0u, 0u, &dval));
    TEST_ASSERT_EQUAL_HEX32(0xAA55AA55u, dval);
    TEST_ASSERT_TRUE(eth_if.dma_desc_write(ETH_BSP_RING_TX, 3u, 3u, 0x55AA55AAu));
    TEST_ASSERT_TRUE(eth_if.dma_desc_read(ETH_BSP_RING_TX, 3u, 3u, &dval));
    TEST_ASSERT_EQUAL_HEX32(0x55AA55AAu, dval);
    TEST_ASSERT_FALSE(eth_if.dma_desc_write(2u, 0u, 0u, 0u));
    TEST_ASSERT_FALSE(eth_if.dma_desc_write(0u, BSP_ETH_DESC_COUNT, 0u, 0u));
    TEST_ASSERT_FALSE(eth_if.dma_desc_write(0u, 0u, BSP_ETH_DESC_WORDS, 0u));
    TEST_ASSERT_FALSE(eth_if.dma_desc_read(0u, 0u, 0u, NULL));
    TEST_ASSERT_FALSE(eth_if.dma_desc_read(2u, 0u, 0u, &dval));
    TEST_ASSERT_FALSE(eth_if.dma_desc_read(0u, BSP_ETH_DESC_COUNT, 0u, &dval));
    TEST_ASSERT_FALSE(eth_if.dma_desc_read(0u, 0u, BSP_ETH_DESC_WORDS, &dval));

    TEST_ASSERT_TRUE(eth_if.dma_desc_addr(ETH_BSP_RING_RX, 0u, &addr));
    TEST_ASSERT_EQUAL_HEX32(0x30000000u, addr);
    TEST_ASSERT_TRUE(eth_if.dma_desc_addr(ETH_BSP_RING_TX, 0u, &addr));
    TEST_ASSERT_EQUAL_HEX32(0x30000040u, addr);
    TEST_ASSERT_FALSE(eth_if.dma_desc_addr(0u, 0u, NULL));
    TEST_ASSERT_FALSE(eth_if.dma_desc_addr(2u, 0u, &addr));
    TEST_ASSERT_FALSE(eth_if.dma_desc_addr(0u, BSP_ETH_DESC_COUNT, &addr));

    TEST_ASSERT_TRUE(eth_if.dma_buf_addr(ETH_BSP_RING_RX, 0u, &addr));
    TEST_ASSERT_EQUAL_HEX32(0x30000100u, addr);
    TEST_ASSERT_TRUE(eth_if.dma_buf_addr(ETH_BSP_RING_TX, 0u, &addr));
    TEST_ASSERT_EQUAL_HEX32(0x30001900u, addr);
    TEST_ASSERT_FALSE(eth_if.dma_buf_addr(0u, 0u, NULL));
    TEST_ASSERT_FALSE(eth_if.dma_buf_addr(2u, 0u, &addr));
    TEST_ASSERT_FALSE(eth_if.dma_buf_addr(0u, BSP_ETH_DESC_COUNT, &addr));

    /* Privileged ISRs set flags only; int_flag_take clears on read */
    TEST_ASSERT_FALSE(eth_if.int_flag_take());
    bsp_eth_exti1_isr_handler();
    TEST_ASSERT_TRUE(eth_if.int_flag_take());
    TEST_ASSERT_FALSE(eth_if.int_flag_take());

    TEST_ASSERT_FALSE(bsp_eth_mac_flag_take());
    bsp_eth_isr_handler();
    TEST_ASSERT_TRUE(bsp_eth_mac_flag_take());
    TEST_ASSERT_FALSE(bsp_eth_mac_flag_take());

    /* Tick hook & unauthorized caller rejection on every hook */
    (void)eth_if.tick_ms();
    bsp_svc_set_active_caller(&other_tok);
    TEST_ASSERT_FALSE(eth_if.mdio_read(0u, 0u, &mdio_val));
    TEST_ASSERT_FALSE(eth_if.mdio_write(0u, 0u, 0u));
    eth_if.phy_reset_assert();
    eth_if.phy_reset_release();
    TEST_ASSERT_FALSE(eth_if.phy_reset_is_released());
    TEST_ASSERT_FALSE(eth_if.mac_read(0u, &mac_val));
    TEST_ASSERT_FALSE(eth_if.mac_write(0u, 0u));
    TEST_ASSERT_FALSE(eth_if.dma_desc_write(0u, 0u, 0u, 0u));
    TEST_ASSERT_FALSE(eth_if.dma_desc_read(0u, 0u, 0u, &dval));
    TEST_ASSERT_FALSE(eth_if.int_flag_take());
}


/* -------------------------------------------------------------------------
 * 11. Privileged VBAT Hardware Setup (AC-W3-02)
 * ------------------------------------------------------------------------- */
extern void bsp_pins_test_set_lckr_fail(bool fail);

static void test_vbat_hw_init_ac_w3_02(void)
{
    volatile uint32_t ahb1 = 0u, ahb4 = 0u, apb1l = 0u, apb4 = 0u;
    volatile uint32_t adc2alt = 0u, adc3_ccr = 0u, iser0 = 0u;
    volatile uint8_t  ipr[24];
    bsp_gpio_regs_t   gpioa, gpiod;

    memset(&gpioa, 0, sizeof(gpioa));
    memset(&gpiod, 0, sizeof(gpiod));
    for (uint32_t i = 0u; i < 24u; i++) { ipr[i] = 0u; }

    bsp_vbat_hw_regs_t hw = {
        .rcc_ahb1enr    = &ahb1,
        .rcc_ahb4enr    = &ahb4,
        .rcc_apb1lenr   = &apb1l,
        .rcc_apb4enr    = &apb4,
        .syscfg_adc2alt = &adc2alt,
        .adc3_ccr       = &adc3_ccr,
        .gpioa          = &gpioa,
        .gpiod          = &gpiod,
        .nvic_iser0     = &iser0,
        .nvic_ipr       = ipr
    };

    /* NULL pointer checks (100% MCDC on guard) */
    TEST_ASSERT_FALSE(bsp_vbat_hw_init_regs(NULL));
    bsp_vbat_hw_regs_t bad;
    bad = hw; bad.rcc_ahb1enr    = NULL; TEST_ASSERT_FALSE(bsp_vbat_hw_init_regs(&bad));
    bad = hw; bad.rcc_ahb4enr    = NULL; TEST_ASSERT_FALSE(bsp_vbat_hw_init_regs(&bad));
    bad = hw; bad.rcc_apb1lenr   = NULL; TEST_ASSERT_FALSE(bsp_vbat_hw_init_regs(&bad));
    bad = hw; bad.rcc_apb4enr    = NULL; TEST_ASSERT_FALSE(bsp_vbat_hw_init_regs(&bad));
    bad = hw; bad.syscfg_adc2alt = NULL; TEST_ASSERT_FALSE(bsp_vbat_hw_init_regs(&bad));
    bad = hw; bad.adc3_ccr       = NULL; TEST_ASSERT_FALSE(bsp_vbat_hw_init_regs(&bad));
    bad = hw; bad.gpioa          = NULL; TEST_ASSERT_FALSE(bsp_vbat_hw_init_regs(&bad));
    bad = hw; bad.gpiod          = NULL; TEST_ASSERT_FALSE(bsp_vbat_hw_init_regs(&bad));
    bad = hw; bad.nvic_iser0     = NULL; TEST_ASSERT_FALSE(bsp_vbat_hw_init_regs(&bad));
    bad = hw; bad.nvic_ipr       = NULL; TEST_ASSERT_FALSE(bsp_vbat_hw_init_regs(&bad));

    /* LCKR lock failure path (on host, LCKR bit 16 stays 0 unless hook sets it -> fails cleanly) */
    bsp_pins_test_set_lckr_fail(true);
    TEST_ASSERT_FALSE(bsp_vbat_hw_init_regs(&hw));

    /* Nominal path: LCKR succeeds */
    bsp_pins_test_set_lckr_fail(false);
    bsp_vbat_test_reset();
    bool pd5_act = false;
    TEST_ASSERT_FALSE(vbat_bsp_prestart_check());
    TEST_ASSERT_FALSE(vbat_bsp_pd5_read(NULL));
    TEST_ASSERT_FALSE(vbat_bsp_pd5_read(&pd5_act));

    TEST_ASSERT_TRUE(bsp_vbat_hw_init_regs(&hw));
    TEST_ASSERT_TRUE(vbat_bsp_prestart_check());
    gpiod.IDR = 0u;
    TEST_ASSERT_TRUE(vbat_bsp_pd5_read(&pd5_act));
    TEST_ASSERT_FALSE(pd5_act);
    gpiod.IDR = 0x00000020u;
    TEST_ASSERT_TRUE(vbat_bsp_pd5_read(&pd5_act));
    TEST_ASSERT_TRUE(pd5_act);
    bsp_vbat_bind_pd5_gpio(&gpiod);
    TEST_ASSERT_EQUAL_HEX32(BSP_RCC_AHB1ENR_ADC12EN_Msk, ahb1 & BSP_RCC_AHB1ENR_ADC12EN_Msk);
    TEST_ASSERT_EQUAL_HEX32(BSP_RCC_AHB4ENR_GPIOAEN_Msk | BSP_RCC_AHB4ENR_GPIODEN_Msk | BSP_RCC_AHB4ENR_ADC3EN_Msk,
                            ahb4);
    TEST_ASSERT_EQUAL_HEX32(BSP_RCC_APB1LENR_TIM6EN_Msk, apb1l & BSP_RCC_APB1LENR_TIM6EN_Msk);
    TEST_ASSERT_EQUAL_HEX32(BSP_RCC_APB4ENR_SYSCFGEN_Msk, apb4 & BSP_RCC_APB4ENR_SYSCFGEN_Msk);
    TEST_ASSERT_EQUAL_HEX32(BSP_SYSCFG_ADC2ALT_ROUT1_Msk, adc2alt);
    TEST_ASSERT_EQUAL_HEX32(BSP_ADC3_CCR_VREFEN_Msk, adc3_ccr);
    TEST_ASSERT_EQUAL_UINT8(BSP_VBAT_IRQ_PRIO_ENCODED, ipr[BSP_IRQ_ADC1_2]);
    TEST_ASSERT_TRUE((iser0 & ((uint32_t)1u << BSP_IRQ_ADC1_2)) != 0u);
#if (KDI1_BOARD_REV_D != 0)
    TEST_ASSERT_EQUAL_UINT8(BSP_VBAT_IRQ_PRIO_ENCODED, ipr[BSP_IRQ_EXTI9_5]);
    TEST_ASSERT_TRUE((iser0 & ((uint32_t)1u << BSP_IRQ_EXTI9_5)) != 0u);
#endif
}


/* -------------------------------------------------------------------------
 * 12. Privileged Idempotent bsp_fdcan_shutdown() SVC 0x19 (Lead ask-ufvzbz)
 * ------------------------------------------------------------------------- */
typedef void (*bsp_fdcan_shutdown_obs_fn_t)(uint32_t step, uint32_t icer0, uint32_t icer1, uint32_t apb1henr);
extern void bsp_svc_test_set_fdcan_shutdown_obs(bsp_fdcan_shutdown_obs_fn_t obs);

static uint32_t s_shut_obs_count = 0u;
static uint32_t s_shut_step1_icer0 = 0u;
static uint32_t s_shut_step1_icer1 = 0u;
static uint32_t s_shut_step1_apb1h = 0u;
static uint32_t s_shut_step2_apb1h = 0u;

static void fdcan_shut_obs(uint32_t step, uint32_t icer0, uint32_t icer1, uint32_t apb1henr)
{
    s_shut_obs_count++;
    if (step == 1u) {
        s_shut_step1_icer0 = icer0;
        s_shut_step1_icer1 = icer1;
        s_shut_step1_apb1h = apb1henr;
    } else if (step == 2u) {
        s_shut_step2_apb1h = apb1henr;
    }
}

static void test_fdcan_shutdown_svc(void)
{
    static const uint32_t sc_tok  = 0xA1u;
    static uint32_t can_tok = 0xB2u;
    static const uint32_t mon_tok = 0xC3u;
    bsp_gpio_regs_t gpiod = { 0 };
    bsp_iwdg_regs_t iwdg  = { 0 };
    volatile uint32_t nvic_icer[2] = { 0u, 0u };
    volatile uint32_t rcc_apb1henr = BSP_RCC_APB1HENR_FDCANEN_Msk | 0x02000000u; /* FDCANEN + TIM24EN */

    bsp_svc_bind(&sc_tok, &can_tok, &gpiod, &iwdg);
    bsp_svc_bind_gpioe(&mon_tok, NULL);
    bsp_svc_bind_fdcan_shutdown_regs(nvic_icer, &rcc_apb1henr);
    bsp_svc_test_set_fdcan_shutdown_obs(fdcan_shut_obs);

    /* 1. Post-scheduler unauthorized caller (monitor / NULL) rejected; registers untouched */
    osal_task_handle_t can_h = { &can_tok };
    osal_bsp_set_scheduler_state(true, can_h);
    s_shut_obs_count = 0u;
    TEST_ASSERT_EQUAL(BSP_SVC_ERR_CALLER,
        bsp_svc_dispatch(&mon_tok, (uint32_t)BSP_SVC_ID_FDCAN_SHUTDOWN, 0u));
    TEST_ASSERT_EQUAL(BSP_SVC_ERR_CALLER,
        bsp_svc_dispatch(NULL, (uint32_t)BSP_SVC_ID_FDCAN_SHUTDOWN, 0u));
    TEST_ASSERT_EQUAL_UINT32(0u, s_shut_obs_count);
    TEST_ASSERT_EQUAL_HEX32(BSP_RCC_APB1HENR_FDCANEN_Msk | 0x02000000u, rcc_apb1henr);

    /* 2. Authorized can_inv caller: NVIC_ICER written BEFORE RCC_APB1HENR.FDCANEN cleared */
    s_shut_obs_count = 0u;
    TEST_ASSERT_EQUAL(BSP_SVC_OK,
        bsp_svc_dispatch(&can_tok, (uint32_t)BSP_SVC_ID_FDCAN_SHUTDOWN, 0u));
    TEST_ASSERT_EQUAL_UINT32(2u, s_shut_obs_count);
    TEST_ASSERT_EQUAL_HEX32(0x00280000u, s_shut_step1_icer0);
    TEST_ASSERT_EQUAL_HEX32(0x80000000u, s_shut_step1_icer1);
    TEST_ASSERT_EQUAL_HEX32(BSP_RCC_APB1HENR_FDCANEN_Msk | 0x02000000u, s_shut_step1_apb1h);
    TEST_ASSERT_EQUAL_HEX32(0x02000000u, s_shut_step2_apb1h);
    TEST_ASSERT_EQUAL_HEX32(0x02000000u, rcc_apb1henr);

    /* 3. Idempotent second call via bsp_fdcan_shutdown() wrapper (pre-scheduler & post-scheduler) */
    osal_task_handle_t empty_h = { NULL };
    osal_bsp_set_scheduler_state(false, empty_h);
    bsp_fdcan_shutdown();
    TEST_ASSERT_EQUAL_HEX32(0x02000000u, rcc_apb1henr);

    osal_bsp_set_scheduler_state(true, can_h);
    bsp_svc_set_active_caller(&can_tok);
    bsp_fdcan_shutdown();
    TEST_ASSERT_EQUAL_HEX32(0x02000000u, rcc_apb1henr);
    osal_bsp_set_scheduler_state(false, empty_h);

    /* 4. Unbound registers -> safe no-op BSP_SVC_OK */
    bsp_svc_test_set_fdcan_shutdown_obs(NULL);
    /* WP1-P2D-03: observer bound with NULL nvic_icer or NULL rcc_apb1henr must NOT dereference NULL */
    s_shut_obs_count = 0u;
    bsp_svc_test_set_fdcan_shutdown_obs(fdcan_shut_obs);
    bsp_svc_bind_fdcan_shutdown_regs(NULL, &rcc_apb1henr);
    TEST_ASSERT_EQUAL(BSP_SVC_OK,
        bsp_svc_dispatch(&can_tok, (uint32_t)BSP_SVC_ID_FDCAN_SHUTDOWN, 0u));
    TEST_ASSERT_EQUAL_UINT32(0u, s_shut_obs_count);
    bsp_svc_bind_fdcan_shutdown_regs(nvic_icer, NULL);
    TEST_ASSERT_EQUAL(BSP_SVC_OK,
        bsp_svc_dispatch(&can_tok, (uint32_t)BSP_SVC_ID_FDCAN_SHUTDOWN, 0u));
    TEST_ASSERT_EQUAL_UINT32(0u, s_shut_obs_count);
    bsp_svc_test_set_fdcan_shutdown_obs(NULL);
    bsp_svc_bind_fdcan_shutdown_regs(NULL, NULL);
    TEST_ASSERT_EQUAL(BSP_SVC_OK,
        bsp_svc_dispatch(&can_tok, (uint32_t)BSP_SVC_ID_FDCAN_SHUTDOWN, 0u));
}


/* --- 14. Ruling L-26 R2 (SVC routing) & R4 (R12 close before SysTick) --- */
extern void bsp_rtos_test_set_r12_obs(void (*obs)(uint32_t, uint32_t, uint32_t, uint32_t));

static uint32_t s_ksvc_calls = 0u;
static uint8_t  s_ksvc_last_imm = 0u;
static bsp_svc_host_regs_t s_ksvc_last_regs;

static void fake_kernel_svc(uint8_t imm, const bsp_svc_host_regs_t *regs)
{
    s_ksvc_calls++;
    s_ksvc_last_imm = imm;
    if (regs != NULL) {
        s_ksvc_last_regs = *regs;
    }
}

static uint32_t s_r12_obs_steps[2];
static uint32_t s_r12_obs_rnr[2];
static uint32_t s_r12_obs_rasr[2];
static uint32_t s_r12_obs_systick_ctrl[2];
static uint32_t s_r12_obs_count = 0u;

static void fake_r12_obs(uint32_t step, uint32_t rnr, uint32_t rasr, uint32_t systick_ctrl)
{
    if (s_r12_obs_count < 2u) {
        s_r12_obs_steps[s_r12_obs_count]        = step;
        s_r12_obs_rnr[s_r12_obs_count]          = rnr;
        s_r12_obs_rasr[s_r12_obs_count]         = rasr;
        s_r12_obs_systick_ctrl[s_r12_obs_count] = systick_ctrl;
        s_r12_obs_count++;
    }
}

static void test_rtos_svc_routing_and_r12_close(void)
{
    /* 1. SVC routing: kernel IDs (0, 69, 100..103) pass through with r0-r3, r12, LR untouched */
    bsp_svc_host_regs_t regs = { 0x11111111u, 0x22222222u, 0x33333333u, 0x44444444u, 0x12121212u, 0xFFFFFFFDu };
    uint32_t frame[8] = { 0u };
    const uint8_t kernel_ids[] = { 0u, 69u, 100u, 101u, 102u, 103u };

    s_ksvc_calls = 0u;
    bsp_rtos_host_bind_kernel_svc(NULL);
    TEST_ASSERT_EQUAL(BSP_SVC_ROUTE_KERNEL, bsp_rtos_svc_route(0u, 0xFFFFFFFDu, frame, &regs));

    bsp_rtos_host_bind_kernel_svc(fake_kernel_svc);
    for (size_t i = 0u; i < (sizeof(kernel_ids) / sizeof(kernel_ids[0])); i++) {
        (void)memset(&s_ksvc_last_regs, 0, sizeof(s_ksvc_last_regs));
        TEST_ASSERT_EQUAL(BSP_SVC_ROUTE_KERNEL, bsp_rtos_svc_route(kernel_ids[i], 0xFFFFFFFDu, frame, &regs));
        TEST_ASSERT_EQUAL_UINT8(kernel_ids[i], s_ksvc_last_imm);
        TEST_ASSERT_EQUAL_HEX32(regs.r0,  s_ksvc_last_regs.r0);
        TEST_ASSERT_EQUAL_HEX32(regs.r1,  s_ksvc_last_regs.r1);
        TEST_ASSERT_EQUAL_HEX32(regs.r2,  s_ksvc_last_regs.r2);
        TEST_ASSERT_EQUAL_HEX32(regs.r3,  s_ksvc_last_regs.r3);
        TEST_ASSERT_EQUAL_HEX32(regs.r12, s_ksvc_last_regs.r12);
        TEST_ASSERT_EQUAL_HEX32(regs.lr,  s_ksvc_last_regs.lr);
    }
    TEST_ASSERT_EQUAL_UINT32(6u, s_ksvc_calls);

    /* 2. BSP IDs (0xC0..0xC9, 0xD0..0xD9) dispatch to bsp_svc_trap_dispatch; P2-07 rejects MSP caller */
    bsp_gpio_regs_t gpiod;
    bsp_iwdg_regs_t iwdg;
    int sc_tok = 1;
    int can_tok = 2;
    (void)memset(&gpiod, 0, sizeof(gpiod));
    (void)memset(&iwdg, 0, sizeof(iwdg));
    bsp_svc_bind(&sc_tok, &can_tok, &gpiod, &iwdg);
    bsp_svc_set_active_caller(&sc_tok);
    bsp_svc_set_isr_context(false);

    /* PSP caller (EXC_RETURN bit 2 = 1 -> 0xFFFFFFFD) succeeds */
    frame[0] = 1u;
    TEST_ASSERT_EQUAL(BSP_SVC_ROUTE_BSP, bsp_rtos_svc_route((uint8_t)BSP_SVC_ID_LV_OUTPUT_SET, 0xFFFFFFFDu, frame, &regs));
    TEST_ASSERT_EQUAL_UINT32((uint32_t)BSP_SVC_OK, frame[0]);
    TEST_ASSERT_EQUAL_HEX32(0x00000008u, gpiod.BSRR);

    /* Handler-mode / MSP caller (EXC_RETURN bit 2 = 0 -> 0xFFFFFFF1) rejected (P2-07) */
    frame[0] = 0u;
    TEST_ASSERT_EQUAL(BSP_SVC_ROUTE_BSP, bsp_rtos_svc_route((uint8_t)BSP_SVC_ID_LV_OUTPUT_SET, 0xFFFFFFF1u, frame, &regs));
    TEST_ASSERT_EQUAL_UINT32((uint32_t)BSP_SVC_ERR_CALLER, frame[0]);

    /* NULL stacked_frame safe no-op */
    TEST_ASSERT_EQUAL(BSP_SVC_ROUTE_BSP, bsp_rtos_svc_route((uint8_t)BSP_SVC_ID_LV_OUTPUT_SET, 0xFFFFFFFDu, NULL, &regs));

    /* 3. Gaps (70, 99, 104, 0xBF, 0xCB, 0xCF, 0xDA, 0xFF) rejected with BSP_SVC_ERR_BAD_ID
     *    (0xCA is now BSP_SVC_ID_LV_OUTPUT_VERIFY, covered by test_lv_output_verify_svc_0xca) */
    const uint8_t gap_ids[] = { 70u, 99u, 104u, 0xBFu, 0xCBu, 0xCFu, 0xDAu, 0xFFu };
    for (size_t i = 0u; i < (sizeof(gap_ids) / sizeof(gap_ids[0])); i++) {
        frame[0] = 0u;
        TEST_ASSERT_EQUAL(BSP_SVC_ROUTE_BSP, bsp_rtos_svc_route(gap_ids[i], 0xFFFFFFFDu, frame, &regs));
        TEST_ASSERT_EQUAL_UINT32((uint32_t)BSP_SVC_ERR_BAD_ID, frame[0]);
    }

    /* 4. R4: vPortSetupTimerInterrupt() disables R12 STRICTLY BEFORE SysTick starts */
    bsp_mpu_regs_t fake_mpu;
    bsp_systick_regs_t fake_st;
    (void)memset(&fake_mpu, 0, sizeof(fake_mpu));
    (void)memset(&fake_st, 0, sizeof(fake_st));
    /* Simulate prvSetupMPU() leaving R12 enabled as 0x40000000..0x5FFFFFFF Unpriv RW */
    fake_mpu.RNR  = 12u;
    fake_mpu.RASR = 0x13000039u;

    s_r12_obs_count = 0u;
    bsp_rtos_test_set_r12_obs(fake_r12_obs);
    bsp_rtos_host_bind_timer_regs(&fake_mpu, &fake_st);
    vPortSetupTimerInterrupt();
    bsp_rtos_test_set_r12_obs(NULL);

    TEST_ASSERT_EQUAL_UINT32(2u, s_r12_obs_count);
    /* Step 1: R12 disabled while SysTick CTRL is STILL 0 */
    TEST_ASSERT_EQUAL_UINT32(1u, s_r12_obs_steps[0]);
    TEST_ASSERT_EQUAL_UINT32(12u, s_r12_obs_rnr[0]);
    TEST_ASSERT_EQUAL_HEX32(0u, s_r12_obs_rasr[0]);
    TEST_ASSERT_EQUAL_HEX32(0u, s_r12_obs_systick_ctrl[0]);
    /* Step 2: SysTick configured identically to port.c:1225-1234 (400 MHz / 1 kHz - 1 = 399999) */
    TEST_ASSERT_EQUAL_UINT32(2u, s_r12_obs_steps[1]);
    TEST_ASSERT_EQUAL_UINT32(399999u, fake_st.LOAD);
    TEST_ASSERT_EQUAL_UINT32(0u, fake_st.VAL);
    TEST_ASSERT_EQUAL_HEX32(0x07u, fake_st.CTRL);

    /* NULL pointer branches for 100% MCDC */
    bsp_rtos_setup_timer_and_close_r12_regs(NULL, &fake_st);
    bsp_rtos_setup_timer_and_close_r12_regs(&fake_mpu, NULL);
    bsp_rtos_test_set_r12_obs(fake_r12_obs);
    bsp_rtos_setup_timer_and_close_r12_regs(NULL, &fake_st);
    bsp_rtos_setup_timer_and_close_r12_regs(&fake_mpu, NULL);
    bsp_rtos_test_set_r12_obs(NULL);
}


/* --- 15. Lead Ruling ask-bvzqpk: Bounded Wait / Poll Loop Limit-1 & Timeout Tests --- */
extern void bsp_iwdg_test_set_sr_clear_after(uint32_t polls);
extern void bsp_eth_test_set_mdio_idle_after(uint32_t polls);

static void test_bounded_poll_loops_iwdg_mdio_snapshot(void)
{
    /* (A) bsp_iwdg.c:8 wait_iwdg_sr_clear (BSP_IWDG_SR_POLL_TIMEOUT = 100000u) */
    bsp_iwdg_regs_t iwdg;
    memset(&iwdg, 0, sizeof(iwdg));
    iwdg.SR = BSP_IWDG_SR_BUSY_Msk;

    /* Limit-1 success (kills i < 1u and i < LIMIT - 1u) */
    bsp_iwdg_test_set_sr_clear_after(BSP_IWDG_SR_POLL_TIMEOUT - 1u);
    TEST_ASSERT_TRUE(bsp_iwdg_init_regs(&iwdg, BSP_IWDG_PR_DIV32, BSP_IWDG_RLR_VAL, 174u));

    /* Exact-limit timeout (kills i <= LIMIT and i < LIMIT + 1u) */
    bsp_iwdg_test_set_sr_clear_after(BSP_IWDG_SR_POLL_TIMEOUT);
    TEST_ASSERT_FALSE(bsp_iwdg_init_regs(&iwdg, BSP_IWDG_PR_DIV32, BSP_IWDG_RLR_VAL, 174u));

    /* Never-arrives timeout (SR stays busy, hook disabled) */
    bsp_iwdg_test_set_sr_clear_after(0u);
    iwdg.SR = BSP_IWDG_SR_BUSY_Msk;
    TEST_ASSERT_FALSE(bsp_iwdg_init_regs(&iwdg, BSP_IWDG_PR_DIV32, BSP_IWDG_RLR_VAL, 174u));

    /* (B) bsp_eth.c:117 wait_mdio_idle (BSP_ETH_MDIO_POLL_LIMIT = 50000u) */
    uint32_t mac_regs[BSP_ETH_MAC_REG_WINDOW_SIZE / 4u];
    uint32_t eth_tok = 0xE7u;
    bsp_gpio_regs_t gpiod;
    memset(mac_regs, 0, sizeof(mac_regs));
    memset(&gpiod, 0, sizeof(gpiod));
    bsp_svc_bind_eth_caller(&eth_tok);
    bsp_svc_set_active_caller(&eth_tok);
    bsp_svc_set_isr_context(false);
    bsp_eth_bind_hw(mac_regs, BSP_ETH_MAC_REG_WINDOW_SIZE / 4u, &gpiod);
    mac_regs[BSP_ETH_MACMDIODR_OFFSET >> 2u] = 0x786Du;
    eth_bsp_if_t eth_if;
    TEST_ASSERT_TRUE(bsp_eth_get_if(&eth_if));
    uint16_t val = 0u;

    /* Limit-1 success (kills i < 1u and i < LIMIT - 1u) */
    bsp_eth_test_set_mdio_idle_after(BSP_ETH_MDIO_POLL_LIMIT - 1u);
    TEST_ASSERT_TRUE(eth_if.mdio_read(1u, 1u, &val));
    TEST_ASSERT_EQUAL_HEX16(0x786Du, val);

    /* Exact-limit timeout (kills i <= LIMIT and i < LIMIT + 1u) */
    bsp_eth_test_set_mdio_idle_after(BSP_ETH_MDIO_POLL_LIMIT);
    TEST_ASSERT_FALSE(eth_if.mdio_read(1u, 1u, &val));

    /* Never-arrives timeout (MB stays set, hook disabled) */
    bsp_eth_test_set_mdio_idle_after(0u);
    mac_regs[BSP_ETH_MACMDIOAR_OFFSET >> 2u] = BSP_ETH_MDIOAR_MB_Msk;
    TEST_ASSERT_FALSE(eth_if.mdio_read(1u, 1u, &val));

    /* (C) bsp_verdict_q.c:226 bsp_snapshot_read (bounded by max_retries) */
    uint8_t tx_snap[8] = { 1u, 2u, 3u, 4u, 5u, 6u, 7u, 8u };
    uint8_t rx_snap[8] = { 0u };
    bsp_verdict_q_init();
    TEST_ASSERT_TRUE(bsp_snapshot_write(tx_snap, sizeof(tx_snap)));

    /* Limit-1 success: max_retries=4, tears on attempts 0,1,2 -> succeeds on attempt 3 (kills < 1u and < max_retries-1) */
    bsp_snapshot_test_set_tear_count(3u);
    TEST_ASSERT_TRUE(bsp_snapshot_read(rx_snap, sizeof(rx_snap), 4u));
    TEST_ASSERT_EQUAL_UINT8_ARRAY(tx_snap, rx_snap, sizeof(tx_snap));

    /* Exact-limit timeout: max_retries=4, tears on all 4 attempts -> returns false (kills <= max_retries and < max_retries+1) */
    bsp_snapshot_test_set_tear_count(4u);
    TEST_ASSERT_FALSE(bsp_snapshot_read(rx_snap, sizeof(rx_snap), 4u));

    /* Never-arrives timeout: persistent tearing -> returns false */
    bsp_snapshot_test_set_tear_count(100u);
    TEST_ASSERT_FALSE(bsp_snapshot_read(rx_snap, sizeof(rx_snap), 4u));
    bsp_snapshot_test_set_tear_count(0u);
}


/* --- 16. Lead Ruling L-27: All 20 SVC Stubs, frame[1] out_val Delivery (CD-02), & ABI Preservation --- */
static uint32_t fake_l27_sup_safety(const void *caller, bool in_isr, uint32_t tok, uint32_t seq, uint32_t now)
{
    (void)caller; (void)in_isr;
    return (tok ^ seq ^ now);
}

static uint32_t fake_l27_sup_qm(const void *caller, bool in_isr, uint32_t id, uint32_t seq, uint32_t now)
{
    (void)caller; (void)in_isr;
    return (id + seq + now);
}

static void test_l27_svc_stub_abi_all_20_ids_and_out_val(void)
{
    static uint32_t sc_tok  = 0x11u;
    static uint32_t can_tok = 0x22u;
    static uint32_t mon_tok = 0x33u;
    static uint32_t eth_tok = 0x44u;
    bsp_gpio_regs_t gpiod = { 0 };
    bsp_gpio_regs_t gpioe = { 0 };
    bsp_iwdg_regs_t iwdg  = { 0 };

    bsp_svc_bind(&sc_tok, &can_tok, &gpiod, &iwdg);
    bsp_svc_bind_gpioe(&mon_tok, &gpioe);
    bsp_svc_bind_eth_caller(&eth_tok);
    bsp_svc_bind_supervision(fake_l27_sup_safety, fake_l27_sup_qm);
    bsp_svc_set_isr_context(false);

    /* 1. RESET_REASON_GET (0xC6) through real bsp_rtos_svc_route -> bsp_svc_trap_dispatch:
     *    proves out_val written to frame[1] while frame[2] and frame[3] stay untouched (CD-02) */
    uint32_t raw_rsr = BSP_RCC_RSR_IWDG1_Msk | BSP_RCC_RSR_POR_Msk;
    bsp_reset_reason_t rr_cap;
    TEST_ASSERT_TRUE(bsp_reset_reason_capture_regs(&raw_rsr, &rr_cap));
    bsp_svc_set_active_caller(&mon_tok);

    uint32_t frame[8] = { 0u, 0xBAD00001u, 0xCAFEBABEu, 0xDEAD1234u, 0u, 0u, 0u, 0u };
    bsp_svc_host_regs_t hregs = { 0u, 0u, 0u, 0u, 0u, 0xFFFFFFFDu };
    TEST_ASSERT_EQUAL(BSP_SVC_ROUTE_BSP,
        bsp_rtos_svc_route((uint8_t)BSP_SVC_ID_RESET_REASON_GET, 0xFFFFFFFDu, frame, &hregs));
    TEST_ASSERT_EQUAL_UINT32((uint32_t)BSP_SVC_OK, frame[0]);
    TEST_ASSERT_EQUAL_HEX32(BSP_RCC_RSR_IWDG1_Msk | BSP_RCC_RSR_POR_Msk, frame[1]);
    TEST_ASSERT_EQUAL_HEX32(0xCAFEBABEu, frame[2]); /* r2 preserved */
    TEST_ASSERT_EQUAL_HEX32(0xDEAD1234u, frame[3]); /* r3 (out ptr) preserved */

    /* Same via unprivileged wrapper bsp_svc_read_u32 -> bsp_svc_trap_reset_reason_get */
    uint32_t out_rsr = 0u;
    TEST_ASSERT_EQUAL(BSP_SVC_OK, bsp_svc_read_u32(BSP_SVC_ID_RESET_REASON_GET, 0u, &out_rsr));
    TEST_ASSERT_EQUAL_HEX32(BSP_RCC_RSR_IWDG1_Msk | BSP_RCC_RSR_POR_Msk, out_rsr);
    TEST_ASSERT_EQUAL_HEX32(BSP_RCC_RSR_IWDG1_Msk | BSP_RCC_RSR_POR_Msk, bsp_reset_reason_get().raw_rsr);

    /* MSP / Handler-mode caller rejected on 0xC6 with frame[0]=ERR_CALLER, frame[1]=0 */
    frame[1] = 0xFFFFFFFFu;
    TEST_ASSERT_EQUAL(BSP_SVC_ROUTE_BSP,
        bsp_rtos_svc_route((uint8_t)BSP_SVC_ID_RESET_REASON_GET, 0xFFFFFFF1u, frame, &hregs));
    TEST_ASSERT_EQUAL_UINT32((uint32_t)BSP_SVC_ERR_CALLER, frame[0]);
    TEST_ASSERT_EQUAL_UINT32(0u, frame[1]);

    /* 2. Supervision check-in 0xC7 & 0xC8 deliver 3 args (a0,a1,a2) and return out_val via frame[1] */
    uint32_t sup_st = 0u;
    bsp_svc_set_active_caller(&sc_tok);
    TEST_ASSERT_EQUAL(BSP_SVC_OK, bsp_svc_supervision_checkin_safety(0x5A01u, 7u, 1000u, &sup_st));
    TEST_ASSERT_EQUAL_UINT32(0x5A01u ^ 7u ^ 1000u, sup_st);
    TEST_ASSERT_EQUAL(BSP_SVC_OK, bsp_svc_supervision_checkin_safety(0x5A01u, 7u, 1000u, NULL));

    TEST_ASSERT_EQUAL(BSP_SVC_OK, bsp_svc_supervision_checkin_qm(2u, 11u, 2000u, &sup_st));
    TEST_ASSERT_EQUAL_UINT32(2u + 11u + 2000u, sup_st);
    TEST_ASSERT_EQUAL(BSP_SVC_OK, bsp_svc_supervision_checkin_qm(2u, 11u, 2000u, NULL));

    /* 3. Exercise EVERY remaining ID through bsp_svc_call / trap_by_id for 100% L/B/MCDC */
    bsp_svc_set_active_caller(&sc_tok);
    TEST_ASSERT_EQUAL(BSP_SVC_OK, bsp_svc_call(BSP_SVC_ID_LV_OUTPUT_SET, 1u));
    TEST_ASSERT_EQUAL(BSP_SVC_OK, bsp_svc_call(BSP_SVC_ID_IWDG_REFRESH, 0u));
    TEST_ASSERT_EQUAL(BSP_SVC_OK, bsp_svc_call(BSP_SVC_ID_SUPERVISION_CHECKIN_SAFETY, 1u));
    TEST_ASSERT_EQUAL(BSP_SVC_OK, bsp_svc_call(BSP_SVC_ID_SUPERVISION_CHECKIN_QM, 1u));
    TEST_ASSERT_EQUAL(BSP_SVC_OK, bsp_svc_dispatch(&sc_tok, (uint32_t)BSP_SVC_ID_SUPERVISION_CHECKIN_SAFETY, 1u));
    TEST_ASSERT_EQUAL(BSP_SVC_OK, bsp_svc_dispatch(&sc_tok, (uint32_t)BSP_SVC_ID_SUPERVISION_CHECKIN_QM, 1u));

    bsp_svc_set_active_caller(&can_tok);
    TEST_ASSERT_EQUAL(BSP_SVC_OK, bsp_svc_call(BSP_SVC_ID_PD2_CAN_STB, 1u));
    TEST_ASSERT_EQUAL(BSP_SVC_OK_TRUE, bsp_svc_call(BSP_SVC_ID_PD2_CAN_STB_GET, 0u));
    TEST_ASSERT_EQUAL(BSP_SVC_OK, bsp_svc_call(BSP_SVC_ID_FDCAN_SHUTDOWN, 0u));

    bsp_svc_set_active_caller(&mon_tok);
    TEST_ASSERT_EQUAL(BSP_SVC_OK, bsp_svc_call(BSP_SVC_ID_LED_SET, 1u));
    TEST_ASSERT_EQUAL(BSP_SVC_OK, bsp_svc_call(BSP_SVC_ID_STATUS_IN_GET, 0u));
    TEST_ASSERT_EQUAL(BSP_SVC_OK, bsp_svc_call(BSP_SVC_ID_RESET_REASON_GET, 0u));

    bsp_svc_set_active_caller(&eth_tok);
    const bsp_svc_id_t eth_ids[10] = {
        BSP_SVC_ID_ETH_MDIO_READ, BSP_SVC_ID_ETH_MDIO_WRITE,
        BSP_SVC_ID_ETH_PHY_RST_ASSERT, BSP_SVC_ID_ETH_PHY_RST_RELEASE,
        BSP_SVC_ID_ETH_PHY_RST_IS_REL, BSP_SVC_ID_ETH_MAC_READ,
        BSP_SVC_ID_ETH_MAC_WRITE, BSP_SVC_ID_ETH_DMA_DESC_READ,
        BSP_SVC_ID_ETH_DMA_DESC_WRITE, BSP_SVC_ID_ETH_INT_FLAG_TAKE
    };
    for (size_t i = 0u; i < 10u; i++) {
        TEST_ASSERT_EQUAL(BSP_SVC_OK, bsp_svc_call(eth_ids[i], 0u));
    }

    /* Bad ID rejected by trap_by_id default branch */
    TEST_ASSERT_EQUAL(BSP_SVC_ERR_BAD_ID, bsp_svc_call((bsp_svc_id_t)0xFFu, 0u));
}



/* --- 18. WP2-L6-01 (Lead ask-nb5plu): SVC 0xCA BSP_SVC_ID_LV_OUTPUT_VERIFY GPIO_SM_0 read-back --- */
extern void bsp_pins_test_bind_lv_verify_gpiod(const bsp_gpio_regs_t *gpiod);

static void lv_verify_set_good(bsp_gpio_regs_t *g, bool on)
{
    (void)memset(g, 0, sizeof(*g));
    g->MODER = 0x00000040u;             /* MODER3 = 01 */
    g->ODR   = on ? 0x00000008u : 0u;   /* ODR3 */
}

static void test_lv_output_verify_svc_0xca(void)
{
    static uint32_t sc_tok  = 0x51u;
    static uint32_t can_tok = 0x52u;
    bsp_gpio_regs_t gpiod;
    bsp_gpio_regs_t mock;
    bsp_iwdg_regs_t iwdg;
    uint32_t frame[8] = { 0u };
    bsp_svc_host_regs_t hregs = { 0u, 0u, 0u, 0u, 0u, 0xFFFFFFFDu };

    TEST_ASSERT_EQUAL_UINT32(0xCAu, (uint32_t)BSP_SVC_ID_LV_OUTPUT_VERIFY);
    (void)memset(&iwdg, 0, sizeof(iwdg));
    bsp_pins_test_bind_lv_verify_gpiod(NULL);
    bsp_svc_bind(&sc_tok, &can_tok, &gpiod, &iwdg);
    bsp_svc_set_isr_context(false);

    /* Authorized match, expected OFF and expected ON -> OK_TRUE */
    lv_verify_set_good(&gpiod, false);
    bsp_svc_set_active_caller(&sc_tok);
    TEST_ASSERT_EQUAL(BSP_SVC_OK_TRUE, bsp_svc_call(BSP_SVC_ID_LV_OUTPUT_VERIFY, 0u));
    lv_verify_set_good(&gpiod, true);
    TEST_ASSERT_EQUAL(BSP_SVC_OK_TRUE, bsp_svc_call(BSP_SVC_ID_LV_OUTPUT_VERIFY, 1u));

    /* Authorized mismatch -> OK (never OK_TRUE) */
    TEST_ASSERT_EQUAL(BSP_SVC_OK, bsp_svc_call(BSP_SVC_ID_LV_OUTPUT_VERIFY, 0u));
    lv_verify_set_good(&gpiod, false);
    TEST_ASSERT_EQUAL(BSP_SVC_OK, bsp_svc_call(BSP_SVC_ID_LV_OUTPUT_VERIFY, 1u));

    /* Each GPIO_SM_0 predicate independently false -> mismatch */
    lv_verify_set_good(&gpiod, false);
    gpiod.MODER = 0x00000000u; /* MODER3 = 00 input */
    TEST_ASSERT_EQUAL(BSP_SVC_OK, bsp_svc_call(BSP_SVC_ID_LV_OUTPUT_VERIFY, 0u));
    lv_verify_set_good(&gpiod, false);
    gpiod.MODER = 0x000000C0u; /* MODER3 = 11 analog */
    TEST_ASSERT_EQUAL(BSP_SVC_OK, bsp_svc_call(BSP_SVC_ID_LV_OUTPUT_VERIFY, 0u));
    lv_verify_set_good(&gpiod, false);
    gpiod.OTYPER = 0x00000008u; /* OT3 = 1 open-drain */
    TEST_ASSERT_EQUAL(BSP_SVC_OK, bsp_svc_call(BSP_SVC_ID_LV_OUTPUT_VERIFY, 0u));
    lv_verify_set_good(&gpiod, false);
    gpiod.PUPDR = 0x00000040u; /* PUPDR3 = 01 pull-up */
    TEST_ASSERT_EQUAL(BSP_SVC_OK, bsp_svc_call(BSP_SVC_ID_LV_OUTPUT_VERIFY, 0u));

    /* Unauthorized callers -> ERR_CALLER (even with matching registers) */
    lv_verify_set_good(&gpiod, false);
    bsp_svc_set_active_caller(&can_tok);
    TEST_ASSERT_EQUAL(BSP_SVC_ERR_CALLER, bsp_svc_call(BSP_SVC_ID_LV_OUTPUT_VERIFY, 0u));
    bsp_svc_set_active_caller(NULL);
    TEST_ASSERT_EQUAL(BSP_SVC_ERR_CALLER, bsp_svc_call(BSP_SVC_ID_LV_OUTPUT_VERIFY, 0u));
    TEST_ASSERT_EQUAL(BSP_SVC_ERR_CALLER, bsp_svc_dispatch(NULL, (uint32_t)BSP_SVC_ID_LV_OUTPUT_VERIFY, 0u));
    TEST_ASSERT_EQUAL(BSP_SVC_ERR_CALLER, bsp_svc_dispatch(&can_tok, (uint32_t)BSP_SVC_ID_LV_OUTPUT_VERIFY, 0u));

    /* arg0 > 1 -> ERR_BAD_ARG (authorized caller) */
    bsp_svc_set_active_caller(&sc_tok);
    TEST_ASSERT_EQUAL(BSP_SVC_ERR_BAD_ARG, bsp_svc_call(BSP_SVC_ID_LV_OUTPUT_VERIFY, 2u));
    TEST_ASSERT_EQUAL(BSP_SVC_ERR_BAD_ARG, bsp_svc_call(BSP_SVC_ID_LV_OUTPUT_VERIFY, 0xFFFFFFFFu));

    /* Through the SVC route: PSP caller match, handler-mode (MSP) caller rejected (P2-07) */
    frame[0] = 0u;
    TEST_ASSERT_EQUAL(BSP_SVC_ROUTE_BSP,
        bsp_rtos_svc_route((uint8_t)BSP_SVC_ID_LV_OUTPUT_VERIFY, 0xFFFFFFFDu, frame, &hregs));
    TEST_ASSERT_EQUAL_UINT32((uint32_t)BSP_SVC_OK_TRUE, frame[0]);
    frame[0] = 0u;
    TEST_ASSERT_EQUAL(BSP_SVC_ROUTE_BSP,
        bsp_rtos_svc_route((uint8_t)BSP_SVC_ID_LV_OUTPUT_VERIFY, 0xFFFFFFF1u, frame, &hregs));
    TEST_ASSERT_EQUAL_UINT32((uint32_t)BSP_SVC_ERR_CALLER, frame[0]);

    /* Direct stub entry bsp_svc_trap_lv_output_verify (host mirror of svc #0xCA) */
    TEST_ASSERT_EQUAL(BSP_SVC_OK_TRUE, bsp_svc_trap_lv_output_verify(0u, 0u, 0u, NULL));

    /* Unbound GPIOD on host -> mismatch (fail-closed), and direct NULL regs -> false */
    bsp_svc_bind(&sc_tok, &can_tok, NULL, &iwdg);
    TEST_ASSERT_EQUAL(BSP_SVC_OK, bsp_svc_call(BSP_SVC_ID_LV_OUTPUT_VERIFY, 0u));
    TEST_ASSERT_FALSE(bsp_pins_lv_output_verify_regs(NULL, false));

    /* Host mock hook overrides the bound GPIOD image; clearing it restores the bound image */
    lv_verify_set_good(&gpiod, false);
    lv_verify_set_good(&mock, true);
    bsp_svc_bind(&sc_tok, &can_tok, &gpiod, &iwdg);
    bsp_pins_test_bind_lv_verify_gpiod(&mock);
    TEST_ASSERT_EQUAL(BSP_SVC_OK, bsp_svc_call(BSP_SVC_ID_LV_OUTPUT_VERIFY, 0u));
    TEST_ASSERT_EQUAL(BSP_SVC_OK_TRUE, bsp_svc_call(BSP_SVC_ID_LV_OUTPUT_VERIFY, 1u));
    bsp_pins_test_bind_lv_verify_gpiod(NULL);
    TEST_ASSERT_EQUAL(BSP_SVC_OK_TRUE, bsp_svc_call(BSP_SVC_ID_LV_OUTPUT_VERIFY, 0u));
}

/* --- 17. Architecture Invariant AI-1 (ask-cuwjaa): Single Priority-6 Task Enforcement --- */
static void test_ai1_single_prio6_task_enforcement(void)
{
    uint32_t stack1[64], stack2[64], stack3[64];
    osal_task_storage_t tcb1, tcb2, tcb3;
    osal_task_handle_t h1 = { NULL }, h2 = { NULL }, h3 = { NULL };

    osal_bsp_set_context(false, true);
    osal_bsp_reset_prio6_guard();

    /* First prio-6 task (safety_ctrl) succeeds */
    osal_task_cfg_t c1 = { "safety_ctrl", dummy_task, NULL, stack1, &tcb1, 64u, OSAL_PRIO_SAFETY_CTRL, false };
    TEST_ASSERT_EQUAL(OSAL_OK, osal_task_create_static(&c1, &h1));
    TEST_ASSERT_NOT_NULL(h1.impl);

    /* Second prio-6 task MUST be rejected */
    osal_task_cfg_t c2 = { "rogue_prio6", dummy_task, NULL, stack2, &tcb2, 64u, OSAL_PRIO_SAFETY_CTRL, false };
    TEST_ASSERT_EQUAL(OSAL_ERR_PARAM, osal_task_create_static(&c2, &h2));
    TEST_ASSERT_NULL(h2.impl);

    /* Priority > 6 also rejected */
    c2.priority = (uint8_t)(OSAL_PRIO_SAFETY_CTRL + 1u);
    TEST_ASSERT_EQUAL(OSAL_ERR_PARAM, osal_task_create_static(&c2, &h2));

    /* Task at priority 5 MUST still be accepted */
    osal_task_cfg_t c3 = { "can_inv_p5", dummy_task, NULL, stack3, &tcb3, 64u, (uint8_t)(OSAL_PRIO_SAFETY_CTRL - 1u), false };
    TEST_ASSERT_EQUAL(OSAL_OK, osal_task_create_static(&c3, &h3));
    TEST_ASSERT_NOT_NULL(h3.impl);

    /* Full app_init_run() MUST fail (APP_INIT_ERR_TASK_CREATE) when a prio-6 task already exists */
    app_init_cfg_t cfg;
    (void)memset(&cfg, 0, sizeof(cfg));
    cfg.service_timeout_ms = 30000u;
    s_sched_start_calls = 0u;
    osal_bsp_set_scheduler_state(false, (osal_task_handle_t){ NULL });
    TEST_ASSERT_EQUAL(APP_INIT_ERR_TASK_CREATE, app_init_run(&cfg));
    TEST_ASSERT_EQUAL_UINT32(0u, s_sched_start_calls);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_verdict_q_pass_enc_and_snapshot);
    RUN_TEST(test_svc_and_pd2);
    RUN_TEST(test_iwdg_window_and_init);
    RUN_TEST(test_reset_reason);
    RUN_TEST(test_selftest_and_config_block);
    RUN_TEST(test_mpu_tasks_axi_subregions);
    RUN_TEST(test_osal_static_primitives);
    RUN_TEST(test_led_status_in_and_barrier);
    RUN_TEST(test_app_init_composition_root);
    RUN_TEST(test_verdict_q_fail_overwrite_and_sup_svc);
    RUN_TEST(test_eth_bsp_ir_wp5);
    RUN_TEST(test_vbat_hw_init_ac_w3_02);
    RUN_TEST(test_fdcan_shutdown_svc);
    RUN_TEST(test_rtos_svc_routing_and_r12_close);
    RUN_TEST(test_bounded_poll_loops_iwdg_mdio_snapshot);
    RUN_TEST(test_l27_svc_stub_abi_all_20_ids_and_out_val);
    RUN_TEST(test_ai1_single_prio6_task_enforcement);
    RUN_TEST(test_lv_output_verify_svc_0xca);
#if (KDI1_BOARD_REV_E != 0)
    RUN_TEST(test_ext_wdg_rev_e);
#endif
    return UNITY_END();
}
