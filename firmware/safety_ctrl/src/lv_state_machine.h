#ifndef LV_STATE_MACHINE_H
#define LV_STATE_MACHINE_H

#include <stdbool.h>
#include <stdint.h>
#include "safety_ctrl.h"
#include "safety_ram_sm3.h"
#include "program_flow.h"

typedef struct {
    uint32_t         now_ms;
    bool             selftest_passed;
    bool             runtime_selftest_fault;
    bool             gpio_sm0_fault;
    bool             vbat_io_ok;
    uint32_t         vbat_mv;
    uint32_t         vbat_sample_seq;
    bool             vbat_valid;
    bool             inv_telemetry_present;
    bool             inv_is_disabled;
    bool             inv_fault_active;
#if (SAFETY_CTRL_BOARD_REV_D != 0)
    bool             revd_available;
    bool             ov_fault_io_ok;
    bool             ov_fault_active;
    bool             lv_sense_io_ok;
    bool             lv_out_valid;
    uint32_t         lv_out_mv;
    uint32_t         lv_sample_seq;
#endif
    bool             monitor_fresh_pass;
    bool             supervision_fault;
    bool             grace_expired_fault;
    bool             internal_fault;
    safety_request_t req;
    safety_source_t  req_src;
} lv_sm_inputs_t;

typedef struct {
    bool lv_cmd;
    bool request_inv_disable;
    bool ram_ok;
    bool invalid_state_hit;
} lv_sm_outputs_t;

typedef struct {
    safety_ctrl_cfg_t cfg;
    safety_sm3_u32_t  cfg_crc_sm3;
    safety_sm3_u32_t  init_valid_sm3;
    safety_sm3_u32_t  state_sm3;
    safety_sm3_u32_t  fault_flags_sm3;
    safety_sm3_u32_t  lv_cmd_sm3;
    safety_sm3_u32_t  unlocked_sm3;
    safety_sm3_u32_t  state_enter_ms_sm3;
    safety_sm3_u32_t  lv_cmd_change_ms_sm3;
    safety_sm3_u32_t  last_vbat_seq_sm3;
    safety_sm3_u32_t  last_vbat_seq_ms_sm3;
    safety_sm3_u32_t  vbat_oor_count_sm3;
    safety_sm3_u32_t  vbat_oor_fault_bit_sm3;
#if (SAFETY_CTRL_BOARD_REV_D != 0)
    safety_sm3_u32_t  plaus_start_ms_sm3;
    safety_sm3_u32_t  plaus_active_sm3;
    safety_sm3_u32_t  last_lv_plaus_sm3;
    safety_sm3_u32_t  last_lv_seq_sm3;
    safety_sm3_u32_t  last_lv_seq_ms_sm3;
#endif
    safety_sm3_u32_t  disable_sent_sm3;
    safety_sm3_u32_t  shutdown_timed_out_sm3;
    safety_sm3_u32_t  grace_expired_sm3;
    safety_refusal_t  last_refusal;
} lv_sm_t;

bool           lv_sm_init(lv_sm_t *sm, const safety_ctrl_cfg_t *cfg, uint32_t init_ms);
void           lv_sm_step(lv_sm_t *sm, program_flow_t *pf, const lv_sm_inputs_t *in, lv_sm_outputs_t *out);
void           lv_sm_mark_disable_sent(lv_sm_t *sm);
void           lv_sm_force_internal_fault(lv_sm_t *sm, uint32_t now_ms);
safety_state_t lv_sm_get_state(const lv_sm_t *sm);
uint32_t       lv_sm_get_fault_flags(const lv_sm_t *sm);
bool           lv_sm_get_lv_cmd(const lv_sm_t *sm);
bool           lv_sm_get_unlocked(const lv_sm_t *sm);
bool           lv_sm_get_shutdown_timed_out(const lv_sm_t *sm);

#endif /* LV_STATE_MACHINE_H */
