#ifndef HOST_STUBS_H
#define HOST_STUBS_H

#include <stdbool.h>
#include <stdint.h>
#include "lv_output_regs.h"
#include "selftest_if.h"
#include "supervision_if.h"
#include "vbat_telemetry_if.h"

#define STUB_LV_LOG_CAPACITY (64u)

typedef enum {
    STUB_LV_EVT_NONE = 0u,
    STUB_LV_EVT_LATCH_LOW = 1u,
    STUB_LV_EVT_MODER_OUTPUT = 2u,
    STUB_LV_EVT_SET_LOW = 3u,
    STUB_LV_EVT_SET_HIGH = 4u
} stub_lv_event_t;

typedef struct {
    uint32_t          now_ms;
    bool              selftest_passed;
    selftest_result_t runtime_selftest;

    bool              vbat_io_ok;
    uint32_t          vbat_mv;
    uint32_t          vbat_sample_seq;
    bool              vbat_valid;

    bool              inv_send_disable_ok;
    uint32_t          inv_send_disable_calls;
    bool              inv_telemetry_present;
    bool              inv_is_disabled;
    bool              inv_fault_active;

    bool              revd_available;
    bool              readback_io_ok;
    bool              readback_on;
    bool              readback_valid;
    vbat_tel_status_t vbat_tel_ret;
    bool              vbat_tel_valid;
    uint32_t          lv_out_mv;
    uint32_t          lv_sample_seq;
    bool              lv_out_valid;
    bool              ov_fault_io_ok;
    bool              ov_fault_active;

    uint32_t             iwdg_refresh_calls;

    bool                 scheduler_started;
    supervision_status_t sup_checkin_ret;
    uint32_t             sup_checkin_calls;
    supervision_handle_t sup_last_handle;
    uint32_t             sup_last_seq;
    uint32_t             sup_last_ms;

    lv_gpio_regs_t    gpiod_regs;
    bool              lv_output_state;
    bool              lv_verify_force_fail;
    uint32_t          lv_init_calls;
    uint32_t          lv_set_calls;
    stub_lv_event_t   lv_log[STUB_LV_LOG_CAPACITY];
    uint32_t          lv_log_count;
} host_stubs_t;

extern host_stubs_t g_stubs;

void host_stubs_reset(void);

#endif /* HOST_STUBS_H */
