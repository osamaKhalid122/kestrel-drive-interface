#if defined(SAFETY_CTRL_TEST_HOOKS) && defined(BUILD_PROFILE_RELEASE)
#error "SAFETY_CTRL_TEST_HOOKS hooks must not be compiled in a RELEASE build"
#endif
#include "host_stubs.h"
#include "lv_output_if.h"
#include "vbat_if.h"
#include "inverter_if.h"
#include "revd_if.h"
#include "iwdg_if.h"
#include "time_if.h"
#include "selftest_if.h"
#include <stddef.h>

host_stubs_t g_stubs;

static void stub_lv_log_push(stub_lv_event_t evt)
{
    if (g_stubs.lv_log_count < STUB_LV_LOG_CAPACITY) {
        g_stubs.lv_log[g_stubs.lv_log_count] = evt;
        g_stubs.lv_log_count++;
    }
}

void host_stubs_reset(void)
{
    uint32_t i = 0u;

    g_stubs.now_ms = 0u;
    g_stubs.selftest_passed = true;
    g_stubs.runtime_selftest = SELFTEST_PASS;

    g_stubs.vbat_io_ok = true;
    g_stubs.vbat_mv = 24000u;
    g_stubs.vbat_sample_seq = 1u;
    g_stubs.vbat_valid = true;

    g_stubs.inv_send_disable_ok = true;
    g_stubs.inv_send_disable_calls = 0u;
    g_stubs.inv_telemetry_present = false;
    g_stubs.inv_is_disabled = false;
    g_stubs.inv_fault_active = false;

    g_stubs.revd_available = true;
    g_stubs.readback_io_ok = true;
    g_stubs.readback_on = false;
    g_stubs.readback_valid = true;
    g_stubs.vbat_tel_ret = VBAT_TEL_OK;
    g_stubs.vbat_tel_valid = true;
    g_stubs.lv_out_mv = 0u;
    g_stubs.lv_sample_seq = 1u;
    g_stubs.lv_out_valid = true;
    g_stubs.ov_fault_io_ok = true;
    g_stubs.ov_fault_active = false;

    g_stubs.iwdg_refresh_calls = 0u;

    g_stubs.scheduler_started = false;
    g_stubs.sup_checkin_ret = SUPERVISION_OK;
    g_stubs.sup_checkin_calls = 0u;
    g_stubs.sup_last_handle.slot_token = 0u;
    g_stubs.sup_last_seq = 0u;
    g_stubs.sup_last_ms = 0u;

    /* Reset values of GPIOD per RM0468 §11.4.1-§11.4.7 */
    g_stubs.gpiod_regs.MODER = 0xFFFFFFFFu;
    g_stubs.gpiod_regs.OTYPER = 0x00000000u;
    g_stubs.gpiod_regs.OSPEEDR = 0x00000000u;
    g_stubs.gpiod_regs.PUPDR = 0x00000000u;
    g_stubs.gpiod_regs.IDR = 0x00000000u;
    g_stubs.gpiod_regs.ODR = 0x00000000u;
    g_stubs.gpiod_regs.BSRR = 0x00000000u;

    g_stubs.lv_output_state = false;
    g_stubs.lv_verify_force_fail = false;
    g_stubs.lv_init_calls = 0u;
    g_stubs.lv_set_calls = 0u;
    g_stubs.lv_log_count = 0u;
    for (i = 0u; i < STUB_LV_LOG_CAPACITY; i++) {
        g_stubs.lv_log[i] = STUB_LV_EVT_NONE;
    }
}

void lv_output_init_safe(void)
{
    g_stubs.gpiod_regs.BSRR = LV_PD3_BSRR_RESET;
    g_stubs.gpiod_regs.ODR &= ~LV_PD3_ODR_MASK;
    stub_lv_log_push(STUB_LV_EVT_LATCH_LOW);

    (void)lv_output_regs_init_safe(&g_stubs.gpiod_regs);
    stub_lv_log_push(STUB_LV_EVT_MODER_OUTPUT);

    g_stubs.lv_output_state = false;
    g_stubs.lv_init_calls++;
}

void lv_output_set(bool on)
{
    lv_output_regs_set(&g_stubs.gpiod_regs, on);
    g_stubs.lv_output_state = on;
    g_stubs.lv_set_calls++;
    stub_lv_log_push(on ? STUB_LV_EVT_SET_HIGH : STUB_LV_EVT_SET_LOW);
}

bool lv_output_verify_config(bool expected_on)
{
    bool ok = false;

    if (!g_stubs.lv_verify_force_fail) {
        ok = lv_output_regs_verify_config(&g_stubs.gpiod_regs, expected_on);
    }
    return ok;
}

bool vbat_if_get_mv(uint32_t *mv, uint32_t *sample_seq, bool *valid)
{
    if (mv != NULL) {
        *mv = g_stubs.vbat_mv;
    }
    if (sample_seq != NULL) {
        *sample_seq = g_stubs.vbat_sample_seq;
    }
    if (valid != NULL) {
        *valid = g_stubs.vbat_valid;
    }
    return g_stubs.vbat_io_ok;
}

bool inverter_if_send_disable(void)
{
    g_stubs.inv_send_disable_calls++;
    return g_stubs.inv_send_disable_ok;
}

bool inverter_if_telemetry_present(void)
{
    return g_stubs.inv_telemetry_present;
}

bool inverter_if_is_disabled_state(void)
{
    /* ED-10 contract: MUST return false while telemetry is absent */
    return g_stubs.inv_telemetry_present && g_stubs.inv_is_disabled;
}

bool inverter_if_fault_active(void)
{
    return g_stubs.inv_fault_active;
}

bool revd_if_available(void)
{
    return g_stubs.revd_available;
}

bool revd_if_lv_readback_on(bool *on, bool *valid)
{
    if (on != NULL) {
        *on = g_stubs.readback_on;
    }
    if (valid != NULL) {
        *valid = g_stubs.readback_valid;
    }
    return g_stubs.readback_io_ok;
}

bool ov_fault_if_active(bool *active)
{
    if (active != NULL) {
        *active = g_stubs.ov_fault_active;
    }
    return g_stubs.ov_fault_io_ok;
}

void iwdg_if_refresh(void)
{
    g_stubs.iwdg_refresh_calls++;
}

uint32_t time_if_ms(void)
{
    return g_stubs.now_ms;
}

bool selftest_if_passed(void)
{
    return g_stubs.selftest_passed;
}

selftest_result_t selftest_if_runtime_status(void)
{
    return g_stubs.runtime_selftest;
}

bool osal_scheduler_started(void)
{
    return g_stubs.scheduler_started;
}

supervision_status_t supervision_checkin_safety(supervision_handle_t handle,
                                                uint32_t seq,
                                                uint32_t now_ms)
{
    g_stubs.sup_checkin_calls++;
    g_stubs.sup_last_handle = handle;
    g_stubs.sup_last_seq = seq;
    g_stubs.sup_last_ms = now_ms;
    return g_stubs.sup_checkin_ret;
}

vbat_tel_status_t vbat_telemetry_get(vbat_telemetry_snapshot_t *out_snap)
{
    vbat_tel_status_t ret = g_stubs.vbat_tel_ret;
    if (out_snap == NULL) {
        ret = VBAT_TEL_ERR_PARAM;
    } else if (ret == VBAT_TEL_OK) {
        out_snap->vbat_median_mv = g_stubs.vbat_mv;
        out_snap->vbat_ema_mv = g_stubs.vbat_mv;
        out_snap->vdda_mv = 3300u;
        out_snap->lv_out_mv = g_stubs.lv_out_mv;
        out_snap->gain_ppm = VBAT_TEL_GAIN_NOMINAL_PPM;
        out_snap->sample_seq = g_stubs.lv_sample_seq;
        out_snap->awd_event_count = 0u;
        out_snap->valid = g_stubs.vbat_tel_valid;
        out_snap->calibrated = true;
        out_snap->lv_out_valid = g_stubs.lv_out_valid;
    }
    return ret;
}
