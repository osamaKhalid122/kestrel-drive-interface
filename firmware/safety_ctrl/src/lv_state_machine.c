#include "lv_state_machine.h"
#include <stddef.h>

static bool lv_sm_valid_source(safety_source_t src)
{
    return ((uint32_t)src < SAFETY_SRC_COUNT);
}

static bool lv_sm_source_in_mask(safety_source_t src, uint32_t mask)
{
    /* ED-14 / ED-29 / MISRA Rule 8.9: block-scope LUT eliminates enum bit-shift */
    static const uint32_t k_src_mask[SAFETY_SRC_COUNT] = {
        0x00000001u,
        0x00000002u,
        0x00000004u,
        0x00000008u
    };
    bool allowed = false;

    if (lv_sm_valid_source(src)) {
        if ((mask & k_src_mask[(uint32_t)src]) != 0u) {
            allowed = true;
        }
    }
    return allowed;
}

static uint32_t lv_sm_compute_cfg_crc(const safety_ctrl_cfg_t *cfg)
{
    uint8_t buf[6];
    buf[0] = (uint8_t)(cfg->allowed_sources_mask & 0xFFu);
    buf[1] = (uint8_t)((cfg->allowed_sources_mask >> 8u) & 0xFFu);
    buf[2] = (uint8_t)((cfg->allowed_sources_mask >> 16u) & 0xFFu);
    buf[3] = (uint8_t)((cfg->allowed_sources_mask >> 24u) & 0xFFu);
    buf[4] = cfg->require_unlock ? 0xA5u : 0x3Cu;
    buf[5] = cfg->inv_fault_cuts_feed ? 0xA5u : 0x3Cu;
    return safety_crc32(buf, sizeof(buf));
}

static bool lv_sm_vbat_in_enable_window(const lv_sm_inputs_t *in)
{
    return (in->vbat_io_ok &&
            in->vbat_valid &&
            (in->vbat_mv >= SAFETY_VBAT_ENABLE_MIN_MV) &&
            (in->vbat_mv <= SAFETY_VBAT_ENABLE_MAX_MV));
}

#if (SAFETY_CTRL_BOARD_REV_D != 0)
static bool lv_sm_ov_is_faulted(const lv_sm_inputs_t *in)
{
    return ((!in->ov_fault_io_ok) || in->ov_fault_active);
}

typedef enum {
    LV_PLAUS_INDETERMINATE = 0u,
    LV_PLAUS_OFF = 1u,
    LV_PLAUS_ON = 2u
} lv_plaus_state_t;

static lv_plaus_state_t lv_sm_classify_plaus(uint32_t vbat_mv,
                                             uint32_t lv_mv,
                                             bool samples_valid)
{
    lv_plaus_state_t cls = LV_PLAUS_INDETERMINATE;

    if (samples_valid && (vbat_mv >= SAFETY_LV_PLAUS_MIN_VBAT_MV)) {
        /* 64-bit integer ratio math (no floats, no division):
         * ON  iff V_LV * 5 >= V_BAT * 4
         * OFF iff V_LV * 5 <= V_BAT * 1
         * Else INDETERMINATE. */
        const uint64_t lv_x5 = (uint64_t)lv_mv * (uint64_t)SAFETY_LV_PLAUS_ON_LV_MUL;
        const uint64_t vbat_x4 = (uint64_t)vbat_mv * (uint64_t)SAFETY_LV_PLAUS_ON_VBAT_MUL;
        const uint64_t vbat_x1 = (uint64_t)vbat_mv * (uint64_t)SAFETY_LV_PLAUS_OFF_VBAT_MUL;

        if (lv_x5 >= vbat_x4) {
            cls = LV_PLAUS_ON;
        } else if (lv_x5 <= vbat_x1) {
            cls = LV_PLAUS_OFF;
        } else {
            cls = LV_PLAUS_INDETERMINATE;
        }
    }
    return cls;
}

static uint32_t lv_sm_eval_plausibility(lv_sm_t *sm,
                                        const lv_sm_inputs_t *in,
                                        bool lv_cmd,
                                        bool vbat_fresh,
                                        bool *out_ram_ok)
{
    uint32_t fault_bit = SAFETY_FAULT_NONE;
    uint32_t change_ms = 0u;
    uint32_t start_ms = 0u;
    uint32_t last_lv_seq = 0u;
    uint32_t last_lv_ms = 0u;
    bool active = false;
    bool ok = true;

    safety_sm3_read_acc(&sm->lv_cmd_change_ms_sm3, &change_ms, &ok);
    safety_sm3_read_acc(&sm->plaus_start_ms_sm3, &start_ms, &ok);
    safety_sm3_read_bool_acc(&sm->plaus_active_sm3, &active, &ok);
    safety_sm3_read_acc(&sm->last_lv_seq_sm3, &last_lv_seq, &ok);
    safety_sm3_read_acc(&sm->last_lv_seq_ms_sm3, &last_lv_ms, &ok);
    *out_ram_ok = ok;

    if (ok) {
        bool lv_fresh = false;
        if (in->lv_sense_io_ok && in->lv_out_valid) {
            if (in->lv_sample_seq != last_lv_seq) {
                safety_sm3_write(&sm->last_lv_seq_sm3, in->lv_sample_seq);
                safety_sm3_write(&sm->last_lv_seq_ms_sm3, in->now_ms);
                lv_fresh = true;
            } else {
                lv_fresh = ((uint32_t)(in->now_ms - last_lv_ms) <= SAFETY_VBAT_STALE_MS);
            }
        }

        {
            const bool samples_valid = in->vbat_io_ok && in->vbat_valid && vbat_fresh && lv_fresh;
            const lv_plaus_state_t cls = lv_sm_classify_plaus(in->vbat_mv, in->lv_out_mv, samples_valid);

            /* Hold last classified state when INDETERMINATE */
            if (cls != LV_PLAUS_INDETERMINATE) {
                safety_sm3_write(&sm->last_lv_plaus_sm3, (uint32_t)cls);
            }

            if (lv_cmd) {
                /* Commanded ON: OFF or INDETERMINATE persisting > 500 ms -> LV_PLAUSIBILITY fault */
                if (cls != LV_PLAUS_ON) {
                    if (!active) {
                        safety_sm3_write_bool(&sm->plaus_active_sm3, true);
                        safety_sm3_write(&sm->plaus_start_ms_sm3, in->now_ms);
                        start_ms = in->now_ms;
                    }
                    if ((uint32_t)(in->now_ms - start_ms) > SAFETY_T_LV_PLAUS_PERSIST_MS) {
                        fault_bit = SAFETY_FAULT_LV_PLAUSIBILITY;
                    }
                } else {
                    safety_sm3_write_bool(&sm->plaus_active_sm3, false);
                }
            } else {
                /* Commanded OFF: blank for 500 ms after PD3 LOW (wrap-safe) */
                const uint32_t off_elapsed_ms = (uint32_t)(in->now_ms - change_ms);
                if (off_elapsed_ms > SAFETY_T_LV_OFF_BLANK_MS) {
                    if (!samples_valid) {
                        /* Invalid/stale samples -> INDETERMINATE persisting > 500 ms -> LV_STUCK_ON */
                        if (!active) {
                            safety_sm3_write_bool(&sm->plaus_active_sm3, true);
                            safety_sm3_write(&sm->plaus_start_ms_sm3, in->now_ms);
                            start_ms = in->now_ms;
                        }
                        if ((uint32_t)(in->now_ms - start_ms) > SAFETY_T_LV_PLAUS_PERSIST_MS) {
                            fault_bit = SAFETY_FAULT_LV_STUCK_ON;
                        }
                    } else if ((in->vbat_mv >= SAFETY_LV_PLAUS_MIN_VBAT_MV) &&
                               (cls != LV_PLAUS_OFF)) {
                        /* After blanking, V_LV * 5 > V_BAT -> immediate LV_STUCK_ON (reset-only) */
                        fault_bit = SAFETY_FAULT_LV_STUCK_ON;
                    } else {
                        /* WP2-FR-23: Valid OFF or valid VBAT < 11000 mV while LV commanded OFF:
                         * skip ratio fault and reset plaus_active (do not latch reset-only 0x800). */
                        safety_sm3_write_bool(&sm->plaus_active_sm3, false);
                    }
                } else {
                    safety_sm3_write_bool(&sm->plaus_active_sm3, false);
                }
            }
        }
    }
    return fault_bit;
}
#endif

/* WP2-FR-09: Track VBAT sample_seq freshness in STANDBY_LV_OFF so frozen VBAT is refused on ENABLE */
static bool lv_sm_track_standby_vbat_fresh(lv_sm_t *sm,
                                           const lv_sm_inputs_t *in,
                                           bool *out_ram_ok)
{
    bool fresh = false;
    uint32_t last_seq = 0u;
    uint32_t last_seq_ms = 0u;
    bool ok = true;

    safety_sm3_read_acc(&sm->last_vbat_seq_sm3, &last_seq, &ok);
    safety_sm3_read_acc(&sm->last_vbat_seq_ms_sm3, &last_seq_ms, &ok);
    *out_ram_ok = ok;

    if (ok && in->vbat_io_ok && in->vbat_valid) {
        if (in->vbat_sample_seq != last_seq) {
            safety_sm3_write(&sm->last_vbat_seq_sm3, in->vbat_sample_seq);
            safety_sm3_write(&sm->last_vbat_seq_ms_sm3, in->now_ms);
            fresh = true;
        } else {
            const uint32_t stale_ms = (uint32_t)(in->now_ms - last_seq_ms);
            fresh = (stale_ms <= SAFETY_VBAT_STALE_MS);
        }
    }
    return fresh;
}

static uint32_t lv_sm_eval_runtime_vbat(lv_sm_t *sm,
                                        const lv_sm_inputs_t *in,
                                        bool *out_ram_ok)
{
    uint32_t fault_bit = SAFETY_FAULT_NONE;
    uint32_t last_seq = 0u;
    uint32_t last_seq_ms = 0u;
    uint32_t oor_count = 0u;
    uint32_t oor_bit = 0u;
    bool ok = true;

    safety_sm3_read_acc(&sm->last_vbat_seq_sm3, &last_seq, &ok);
    safety_sm3_read_acc(&sm->last_vbat_seq_ms_sm3, &last_seq_ms, &ok);
    safety_sm3_read_acc(&sm->vbat_oor_count_sm3, &oor_count, &ok);
    safety_sm3_read_acc(&sm->vbat_oor_fault_bit_sm3, &oor_bit, &ok);
    *out_ram_ok = ok;

    if (ok) {
        if ((!in->vbat_io_ok) || (!in->vbat_valid)) {
            fault_bit = SAFETY_FAULT_VBAT_INVALID;
            safety_sm3_write(&sm->vbat_oor_count_sm3, 0u);
        } else {
            /* AC-01 / ED-29: last_vbat_seq initialized to 0u, last_vbat_seq_ms to t0_ms.
             * WP3 starts sample_seq at 1u. 3 consecutive NEW OOR samples -> cut; >60 ms stale -> fault. */
            if (in->vbat_sample_seq != last_seq) {
                safety_sm3_write(&sm->last_vbat_seq_sm3, in->vbat_sample_seq);
                safety_sm3_write(&sm->last_vbat_seq_ms_sm3, in->now_ms);

                if (in->vbat_mv < SAFETY_VBAT_CUT_MIN_MV) {
                    oor_count++;
                    oor_bit = SAFETY_FAULT_VBAT_UNDERVOLT;
                } else if (in->vbat_mv > SAFETY_VBAT_CUT_MAX_MV) {
                    oor_count++;
                    oor_bit = SAFETY_FAULT_VBAT_OVERVOLT;
                } else {
                    oor_count = 0u;
                    oor_bit = SAFETY_FAULT_NONE;
                }

                safety_sm3_write(&sm->vbat_oor_count_sm3, oor_count);
                safety_sm3_write(&sm->vbat_oor_fault_bit_sm3, oor_bit);

                if (oor_count >= SAFETY_VBAT_DEBOUNCE_SAMPLES) {
                    fault_bit = oor_bit;
                }
            } else {
                const uint32_t stale_ms = (uint32_t)(in->now_ms - last_seq_ms);
                if (stale_ms > SAFETY_VBAT_STALE_MS) {
                    fault_bit = SAFETY_FAULT_VBAT_INVALID;
                }
            }
        }
    }
    return fault_bit;
}

static void lv_sm_set_lv_cmd(lv_sm_t *sm, bool current_cmd, bool next_cmd, uint32_t now_ms)
{
    if (next_cmd != current_cmd) {
        safety_sm3_write(&sm->lv_cmd_change_ms_sm3, now_ms);
#if (SAFETY_CTRL_BOARD_REV_D != 0)
        safety_sm3_write_bool(&sm->plaus_active_sm3, false);
#endif
    }
    safety_sm3_write_bool(&sm->lv_cmd_sm3, next_cmd);
}

static void lv_sm_enter_fault(lv_sm_t *sm,
                              bool current_cmd,
                              uint32_t current_faults,
                              uint32_t new_faults,
                              uint32_t now_ms)
{
    safety_sm3_write(&sm->state_sm3, (uint32_t)SAFETY_STATE_FAULT_OFF);
    safety_sm3_write(&sm->fault_flags_sm3, current_faults | new_faults);
    lv_sm_set_lv_cmd(sm, current_cmd, false, now_ms);
    safety_sm3_write(&sm->state_enter_ms_sm3, now_ms);
    safety_sm3_write(&sm->vbat_oor_count_sm3, 0u);
    safety_sm3_write_bool(&sm->disable_sent_sm3, false);
}

static void lv_sm_handle_unlock_req(lv_sm_t *sm, const lv_sm_inputs_t *in)
{
    if ((in->req == SAFETY_REQ_UNLOCK) || (in->req == SAFETY_REQ_LOCK)) {
        if (lv_sm_source_in_mask(in->req_src, sm->cfg.allowed_sources_mask)) {
            safety_sm3_write_bool(&sm->unlocked_sm3, (in->req == SAFETY_REQ_UNLOCK));
            sm->last_refusal = SAFETY_REFUSE_NONE;
        } else {
            sm->last_refusal = SAFETY_REFUSE_DISALLOWED_SOURCE;
        }
    }
}

static safety_refusal_t lv_sm_check_enable_guards(const lv_sm_t *sm,
                                                  const lv_sm_inputs_t *in,
                                                  bool unlocked,
                                                  bool vbat_fresh)
{
    safety_refusal_t refusal = SAFETY_REFUSE_NONE;

    if (!lv_sm_source_in_mask(in->req_src, sm->cfg.allowed_sources_mask)) {
        refusal = SAFETY_REFUSE_DISALLOWED_SOURCE;
    } else if (sm->cfg.require_unlock && (!unlocked)) {
        refusal = SAFETY_REFUSE_LOCKED;
    } else if ((!in->vbat_io_ok) || (!in->vbat_valid) || (!vbat_fresh)) {
        /* WP2-FR-09: Reject stale/frozen VBAT sample_seq before energizing PD3 */
        refusal = SAFETY_REFUSE_VBAT_INVALID;
    } else if (!lv_sm_vbat_in_enable_window(in)) {
        refusal = SAFETY_REFUSE_VBAT_OUT_OF_RANGE;
#if (SAFETY_CTRL_BOARD_REV_D != 0)
    } else if (!in->revd_available) {
        /* WP2-FR-19: revd_available == false is never a bypass; refuse without latching */
        refusal = SAFETY_REFUSE_REVD_DIAG_UNAVAILABLE;
    } else if (lv_sm_ov_is_faulted(in)) {
        /* WP2-FR-17: Explicit lv on while OV tripped or I/O failed is refused at the request */
        refusal = SAFETY_REFUSE_OV_ACTIVE;
#endif
    } else {
        refusal = SAFETY_REFUSE_NONE;
    }
    return refusal;
}

static uint32_t lv_sm_collect_faults(lv_sm_t *sm,
                                     const lv_sm_inputs_t *in,
                                     bool lv_cmd,
                                     bool check_vbat,
                                     bool check_inv_fault,
                                     bool *out_ram_ok)
{
    uint32_t new_faults = SAFETY_FAULT_NONE;
    bool ram_ok = true;

    if (in->internal_fault || in->gpio_sm0_fault) {
        new_faults |= SAFETY_FAULT_INTERNAL;
    }
    if (in->runtime_selftest_fault) {
        new_faults |= SAFETY_FAULT_SELFTEST;
    }
    if (in->supervision_fault) {
        new_faults |= SAFETY_FAULT_SUPERVISION;
    }
    if (check_vbat) {
        bool vbat_ram_ok = true;
        new_faults |= lv_sm_eval_runtime_vbat(sm, in, &vbat_ram_ok);
        if (!vbat_ram_ok) {
            ram_ok = false;
        }
#if (SAFETY_CTRL_BOARD_REV_D != 0)
        if (!in->revd_available) {
            /* WP2-FR-19: Diagnostics lost while energized -> latch FAULT_OFF */
            new_faults |= SAFETY_FAULT_REVD_DIAG_UNAVAILABLE;
        } else {
            bool plaus_ram_ok = true;
            if (lv_sm_ov_is_faulted(in)) {
                new_faults |= SAFETY_FAULT_OV_HW;
            }
            new_faults |= lv_sm_eval_plausibility(sm, in, lv_cmd, true, &plaus_ram_ok);
            if (!plaus_ram_ok) {
                ram_ok = false;
            }
        }
#else
        (void)lv_cmd;
#endif
    }
    if (check_inv_fault && sm->cfg.inv_fault_cuts_feed && in->inv_fault_active) {
        new_faults |= SAFETY_FAULT_INV_FAULT;
    }
    if (!ram_ok) {
        new_faults |= SAFETY_FAULT_INTERNAL;
    }
    *out_ram_ok = ram_ok;
    return new_faults;
}

bool lv_sm_init(lv_sm_t *sm, const safety_ctrl_cfg_t *cfg, uint32_t init_ms)
{
    bool valid = false;

    if (sm != NULL) {
        /* ED-29: last_vbat_seq = 0u, last_vbat_seq_ms = init_ms (t0_ms) */
        safety_sm3_write(&sm->state_enter_ms_sm3, init_ms);
        safety_sm3_write(&sm->lv_cmd_change_ms_sm3, init_ms);
        safety_sm3_write(&sm->last_vbat_seq_sm3, 0u);
        safety_sm3_write(&sm->last_vbat_seq_ms_sm3, init_ms);
        safety_sm3_write(&sm->vbat_oor_count_sm3, 0u);
        safety_sm3_write(&sm->vbat_oor_fault_bit_sm3, SAFETY_FAULT_NONE);
#if (SAFETY_CTRL_BOARD_REV_D != 0)
        safety_sm3_write(&sm->plaus_start_ms_sm3, init_ms);
        safety_sm3_write_bool(&sm->plaus_active_sm3, false);
        safety_sm3_write(&sm->last_lv_plaus_sm3, (uint32_t)LV_PLAUS_OFF);
        safety_sm3_write(&sm->last_lv_seq_sm3, 0u);
        safety_sm3_write(&sm->last_lv_seq_ms_sm3, init_ms);
#endif
        safety_sm3_write_bool(&sm->disable_sent_sm3, false);
        safety_sm3_write_bool(&sm->shutdown_timed_out_sm3, false);
        safety_sm3_write_bool(&sm->grace_expired_sm3, false);
        safety_sm3_write_bool(&sm->unlocked_sm3, false);
        safety_sm3_write_bool(&sm->lv_cmd_sm3, false);
        sm->last_refusal = SAFETY_REFUSE_NONE;

        /* ED-07 / ED-30: Validate cfg and unify init_valid_sm3 */
        if ((cfg != NULL) &&
            (cfg->allowed_sources_mask != 0u) &&
            ((cfg->allowed_sources_mask & ~SAFETY_VALID_SRC_MASK) == 0u)) {
            sm->cfg = *cfg;
            safety_sm3_write(&sm->cfg_crc_sm3, lv_sm_compute_cfg_crc(&sm->cfg));
            safety_sm3_write_bool(&sm->init_valid_sm3, true);
            safety_sm3_write(&sm->state_sm3, (uint32_t)SAFETY_STATE_SAFE_OFF);
            safety_sm3_write(&sm->fault_flags_sm3, SAFETY_FAULT_NONE);
            valid = true;
        } else {
            sm->cfg.allowed_sources_mask = SAFETY_ENABLE_SOURCES_MASK;
            sm->cfg.require_unlock = SAFETY_REQUIRE_UNLOCK_DEFAULT;
            sm->cfg.inv_fault_cuts_feed = SAFETY_INV_FAULT_CUTS_FEED_DEFAULT;
            safety_sm3_write(&sm->cfg_crc_sm3, lv_sm_compute_cfg_crc(&sm->cfg));
            safety_sm3_write_bool(&sm->init_valid_sm3, false);
            safety_sm3_write(&sm->state_sm3, (uint32_t)SAFETY_STATE_FAULT_OFF);
            safety_sm3_write(&sm->fault_flags_sm3, SAFETY_FAULT_INTERNAL);
            valid = false;
        }
    }
    return valid;
}

void lv_sm_mark_disable_sent(lv_sm_t *sm)
{
    if (sm != NULL) {
        safety_sm3_write_bool(&sm->disable_sent_sm3, true);
    }
}

void lv_sm_force_internal_fault(lv_sm_t *sm, uint32_t now_ms)
{
    if (sm != NULL) {
        uint32_t faults = SAFETY_FAULT_NONE;
        bool cmd = false;
        (void)safety_sm3_read(&sm->fault_flags_sm3, &faults);
        (void)safety_sm3_read_bool(&sm->lv_cmd_sm3, &cmd);
        lv_sm_enter_fault(sm, cmd, faults, SAFETY_FAULT_INTERNAL, now_ms);
    }
}

safety_state_t lv_sm_get_state(const lv_sm_t *sm)
{
    safety_state_t st = SAFETY_STATE_FAULT_OFF;

    if (sm != NULL) {
        uint32_t raw = 0u;
        if (safety_sm3_read(&sm->state_sm3, &raw) &&
            (raw <= (uint32_t)SAFETY_STATE_FAULT_OFF)) {
            st = (safety_state_t)raw;
        }
    }
    return st;
}

uint32_t lv_sm_get_fault_flags(const lv_sm_t *sm)
{
    uint32_t flags = SAFETY_FAULT_INTERNAL;

    if (sm != NULL) {
        uint32_t raw = 0u;
        if (safety_sm3_read(&sm->fault_flags_sm3, &raw)) {
            flags = raw;
        }
    }
    return flags;
}

bool lv_sm_get_lv_cmd(const lv_sm_t *sm)
{
    bool cmd = false;

    if (sm != NULL) {
        (void)safety_sm3_read_bool(&sm->lv_cmd_sm3, &cmd);
    }
    return cmd;
}

bool lv_sm_get_unlocked(const lv_sm_t *sm)
{
    bool unl = false;

    if (sm != NULL) {
        (void)safety_sm3_read_bool(&sm->unlocked_sm3, &unl);
    }
    return unl;
}

bool lv_sm_get_shutdown_timed_out(const lv_sm_t *sm)
{
    bool sto = false;

    if (sm != NULL) {
        (void)safety_sm3_read_bool(&sm->shutdown_timed_out_sm3, &sto);
    }
    return sto;
}

static void lv_sm_step_fault_off(lv_sm_t *sm,
                                 const lv_sm_inputs_t *in,
                                 uint32_t faults,
                                 uint32_t common_faults,
                                 bool init_valid,
                                 bool grace_expired)
{
    const uint32_t all_faults = faults | common_faults;
    safety_sm3_write(&sm->fault_flags_sm3, all_faults);
    lv_sm_set_lv_cmd(sm, false, false, in->now_ms);

    if (in->req == SAFETY_REQ_ENABLE) {
        sm->last_refusal = SAFETY_REFUSE_FAULT_LATCHED;
    } else if (in->req == SAFETY_REQ_DISABLE) {
        sm->last_refusal = lv_sm_valid_source(in->req_src)
                               ? SAFETY_REFUSE_NONE
                               : SAFETY_REFUSE_DISALLOWED_SOURCE;
    } else if (in->req == SAFETY_REQ_CLEAR_FAULT) {
        if (!lv_sm_source_in_mask(in->req_src, SAFETY_CLEAR_FAULT_SOURCES_MASK)) {
            sm->last_refusal = SAFETY_REFUSE_DISALLOWED_SOURCE;
        } else if ((!init_valid) || grace_expired ||
                   ((all_faults & (SAFETY_FAULT_SELFTEST | SAFETY_FAULT_INTERNAL | SAFETY_FAULT_LV_STUCK_ON)) != 0u)) {
            /* ED-28 / WP2-FR-03: SELFTEST, INTERNAL, init failure, and grace expiry clear ONLY on reset */
            sm->last_refusal = SAFETY_REFUSE_NON_CLEARABLE_FAULT;
        } else {
            const bool vbat_latched =
                ((all_faults & (SAFETY_FAULT_VBAT_INVALID |
                                SAFETY_FAULT_VBAT_UNDERVOLT |
                                SAFETY_FAULT_VBAT_OVERVOLT)) != 0u);
            const bool vbat_bad = vbat_latched && (!lv_sm_vbat_in_enable_window(in));
            const bool inv_bad = sm->cfg.inv_fault_cuts_feed && in->inv_fault_active;
#if (SAFETY_CTRL_BOARD_REV_D != 0)
            const bool ov_latched = ((all_faults & SAFETY_FAULT_OV_HW) != 0u);
            const bool ov_bad = ov_latched && ((!in->revd_available) || lv_sm_ov_is_faulted(in));
            const bool revd_latched = ((all_faults & SAFETY_FAULT_REVD_DIAG_UNAVAILABLE) != 0u);
            const bool revd_bad = revd_latched && (!in->revd_available);
            const bool cause_active = (common_faults != SAFETY_FAULT_NONE) || vbat_bad || inv_bad || ov_bad || revd_bad;
#else
            const bool cause_active = (common_faults != SAFETY_FAULT_NONE) || vbat_bad || inv_bad;
#endif

            if (cause_active) {
                sm->last_refusal = SAFETY_REFUSE_CAUSE_STILL_ACTIVE;
            } else {
                safety_sm3_write(&sm->fault_flags_sm3, SAFETY_FAULT_NONE);
                safety_sm3_write(&sm->state_sm3, (uint32_t)SAFETY_STATE_STANDBY_LV_OFF);
                safety_sm3_write(&sm->state_enter_ms_sm3, in->now_ms);
                safety_sm3_write(&sm->last_vbat_seq_ms_sm3, in->now_ms);
                sm->last_refusal = SAFETY_REFUSE_NONE;
            }
        }
    } else {
        lv_sm_handle_unlock_req(sm, in);
    }
}

void lv_sm_step(lv_sm_t *sm, program_flow_t *pf, const lv_sm_inputs_t *in, lv_sm_outputs_t *out)
{
    if ((sm != NULL) && (in != NULL) && (out != NULL)) {
        uint32_t state_u32 = 0u;
        uint32_t faults = 0u;
        uint32_t enter_ms = 0u;
        uint32_t stored_crc = 0u;
        bool lv_cmd = false;
        bool unlocked = false;
        bool init_valid = false;
        bool disable_sent = false;
        bool grace_expired = false;
        bool ram_ok = true;

        out->lv_cmd = false;
        out->request_inv_disable = false;
        out->ram_ok = false;
        out->invalid_state_hit = false;

        program_flow_mark(pf, PF_STEP_SM_FAULT_EVAL);

        safety_sm3_read_acc(&sm->cfg_crc_sm3, &stored_crc, &ram_ok);
        if (stored_crc != lv_sm_compute_cfg_crc(&sm->cfg)) {
            ram_ok = false;
        }
        safety_sm3_read_bool_acc(&sm->init_valid_sm3, &init_valid, &ram_ok);
        safety_sm3_read_acc(&sm->state_sm3, &state_u32, &ram_ok);
        safety_sm3_read_acc(&sm->fault_flags_sm3, &faults, &ram_ok);
        safety_sm3_read_bool_acc(&sm->lv_cmd_sm3, &lv_cmd, &ram_ok);
        safety_sm3_read_bool_acc(&sm->unlocked_sm3, &unlocked, &ram_ok);
        safety_sm3_read_acc(&sm->state_enter_ms_sm3, &enter_ms, &ram_ok);
        safety_sm3_read_bool_acc(&sm->disable_sent_sm3, &disable_sent, &ram_ok);
        safety_sm3_read_bool_acc(&sm->grace_expired_sm3, &grace_expired, &ram_ok);

        if (!ram_ok) {
            lv_sm_enter_fault(sm, false, SAFETY_FAULT_INTERNAL, SAFETY_FAULT_INTERNAL, in->now_ms);
            program_flow_mark(pf, PF_STEP_SM_TRANSITION);
        } else {
            bool sub_ram_ok = true;
            const safety_state_t state = (safety_state_t)state_u32;

            if (in->grace_expired_fault) {
                safety_sm3_write_bool(&sm->grace_expired_sm3, true);
                grace_expired = true;
            }

            program_flow_mark(pf, PF_STEP_SM_TRANSITION);

            switch (state) {
                case SAFETY_STATE_SAFE_OFF: {
                    if (in->internal_fault || in->gpio_sm0_fault) {
                        lv_sm_enter_fault(sm, lv_cmd, faults, SAFETY_FAULT_INTERNAL, in->now_ms);
                    } else if ((!in->selftest_passed) || in->runtime_selftest_fault) {
                        lv_sm_enter_fault(sm, lv_cmd, faults, SAFETY_FAULT_SELFTEST, in->now_ms);
                    } else if (in->supervision_fault) {
                        /* ED-28: Grace expiry latches SUPERVISION -> FAULT_OFF (clear only on reset) */
                        lv_sm_enter_fault(sm, lv_cmd, faults, SAFETY_FAULT_SUPERVISION, in->now_ms);
                    } else if (in->monitor_fresh_pass) {
                        /* ED-03: T1 gated on selftest pass AND first fresh monitor pass */
                        safety_sm3_write(&sm->state_sm3, (uint32_t)SAFETY_STATE_STANDBY_LV_OFF);
                        safety_sm3_write(&sm->state_enter_ms_sm3, in->now_ms);
                    } else if (in->req == SAFETY_REQ_ENABLE) {
                        sm->last_refusal = SAFETY_REFUSE_MONITOR_NOT_READY;
                    } else if (in->req == SAFETY_REQ_CLEAR_FAULT) {
                        sm->last_refusal = SAFETY_REFUSE_WRONG_STATE;
                    } else {
                        lv_sm_handle_unlock_req(sm, in);
                    }
                    break;
                }

                case SAFETY_STATE_STANDBY_LV_OFF: {
                    bool vbat_track_ram_ok = true;
                    const bool vbat_fresh = lv_sm_track_standby_vbat_fresh(sm, in, &vbat_track_ram_ok);
                    uint32_t st_faults = lv_sm_collect_faults(sm, in, lv_cmd, false, false, &sub_ram_ok);
#if (SAFETY_CTRL_BOARD_REV_D != 0)
                    if (in->revd_available) {
                        bool off_plaus_ram_ok = true;
                        st_faults |= lv_sm_eval_plausibility(sm, in, false, vbat_fresh, &off_plaus_ram_ok);
                        if (!off_plaus_ram_ok) {
                            sub_ram_ok = false;
                            st_faults |= SAFETY_FAULT_INTERNAL;
                        }
                    }
#endif
                    if (!vbat_track_ram_ok) {
                        sub_ram_ok = false;
                        st_faults |= SAFETY_FAULT_INTERNAL;
                    }
                    if (st_faults != SAFETY_FAULT_NONE) {
                        lv_sm_enter_fault(sm, lv_cmd, faults, st_faults, in->now_ms);
                    } else if (in->req == SAFETY_REQ_ENABLE) {
                        const safety_refusal_t ref = lv_sm_check_enable_guards(sm, in, unlocked, vbat_fresh);
                        if (ref == SAFETY_REFUSE_NONE) {
                            safety_sm3_write(&sm->state_sm3, (uint32_t)SAFETY_STATE_LV_ENABLING);
                            lv_sm_set_lv_cmd(sm, lv_cmd, true, in->now_ms);
                            safety_sm3_write(&sm->state_enter_ms_sm3, in->now_ms);
                            safety_sm3_write(&sm->vbat_oor_count_sm3, 0u);
                            safety_sm3_write_bool(&sm->shutdown_timed_out_sm3, false);
                            sm->last_refusal = SAFETY_REFUSE_NONE;
                        } else {
                            sm->last_refusal = ref;
                        }
                    } else if (in->req == SAFETY_REQ_DISABLE) {
                        sm->last_refusal = lv_sm_valid_source(in->req_src)
                                               ? SAFETY_REFUSE_NONE
                                               : SAFETY_REFUSE_DISALLOWED_SOURCE;
                    } else if (in->req == SAFETY_REQ_CLEAR_FAULT) {
                        sm->last_refusal = SAFETY_REFUSE_WRONG_STATE;
                    } else {
                        lv_sm_handle_unlock_req(sm, in);
                    }
                    break;
                }

                case SAFETY_STATE_LV_ENABLING: {
                    uint32_t en_faults = lv_sm_collect_faults(sm, in, lv_cmd, true, false, &sub_ram_ok);
                    if ((!in->inv_telemetry_present) &&
                        ((uint32_t)(in->now_ms - enter_ms) >= SAFETY_T_BOOT_MS)) {
                        en_faults |= SAFETY_FAULT_TELEMETRY_TIMEOUT;
                    }

                    if (en_faults != SAFETY_FAULT_NONE) {
                        lv_sm_enter_fault(sm, lv_cmd, faults, en_faults, in->now_ms);
                    } else if (in->req == SAFETY_REQ_DISABLE) {
                        if (lv_sm_valid_source(in->req_src)) {
                            safety_sm3_write(&sm->state_sm3, (uint32_t)SAFETY_STATE_STANDBY_LV_OFF);
                            lv_sm_set_lv_cmd(sm, lv_cmd, false, in->now_ms);
                            safety_sm3_write(&sm->state_enter_ms_sm3, in->now_ms);
                            safety_sm3_write(&sm->vbat_oor_count_sm3, 0u);
                            sm->last_refusal = SAFETY_REFUSE_NONE;
                        } else {
                            sm->last_refusal = SAFETY_REFUSE_DISALLOWED_SOURCE;
                        }
                    } else if (in->inv_telemetry_present) {
                        safety_sm3_write(&sm->state_sm3, (uint32_t)SAFETY_STATE_LV_ON);
                        safety_sm3_write(&sm->state_enter_ms_sm3, in->now_ms);
                    } else if ((in->req == SAFETY_REQ_ENABLE) || (in->req == SAFETY_REQ_CLEAR_FAULT)) {
                        sm->last_refusal = SAFETY_REFUSE_WRONG_STATE;
                    } else {
                        lv_sm_handle_unlock_req(sm, in);
                    }
                    break;
                }

                case SAFETY_STATE_LV_ON: {
                    const uint32_t on_faults = lv_sm_collect_faults(sm, in, lv_cmd, true, true, &sub_ram_ok);
                    if (on_faults != SAFETY_FAULT_NONE) {
                        lv_sm_enter_fault(sm, lv_cmd, faults, on_faults, in->now_ms);
                    } else if (in->req == SAFETY_REQ_DISABLE) {
                        if (lv_sm_valid_source(in->req_src)) {
                            safety_sm3_write(&sm->state_sm3, (uint32_t)SAFETY_STATE_SHUTDOWN);
                            safety_sm3_write(&sm->state_enter_ms_sm3, in->now_ms);
                            safety_sm3_write_bool(&sm->disable_sent_sm3, false);
                            safety_sm3_write_bool(&sm->shutdown_timed_out_sm3, false);
                            out->request_inv_disable = true;
                            sm->last_refusal = SAFETY_REFUSE_NONE;
                        } else {
                            sm->last_refusal = SAFETY_REFUSE_DISALLOWED_SOURCE;
                        }
                    } else if ((in->req == SAFETY_REQ_ENABLE) || (in->req == SAFETY_REQ_CLEAR_FAULT)) {
                        sm->last_refusal = SAFETY_REFUSE_WRONG_STATE;
                    } else {
                        lv_sm_handle_unlock_req(sm, in);
                    }
                    break;
                }

                case SAFETY_STATE_SHUTDOWN: {
                    /* ED-10 T11 predicate: immediate-cut faults override SHUTDOWN; inv_fault excluded */
                    const uint32_t sd_faults = lv_sm_collect_faults(sm, in, lv_cmd, true, false, &sub_ram_ok);
                    if (sd_faults != SAFETY_FAULT_NONE) {
                        lv_sm_enter_fault(sm, lv_cmd, faults, sd_faults, in->now_ms);
                    } else {
                        if ((in->req == SAFETY_REQ_ENABLE) || (in->req == SAFETY_REQ_CLEAR_FAULT)) {
                            sm->last_refusal = SAFETY_REFUSE_WRONG_STATE;
                        } else if ((in->req == SAFETY_REQ_DISABLE) && (!lv_sm_valid_source(in->req_src))) {
                            sm->last_refusal = SAFETY_REFUSE_DISALLOWED_SOURCE;
                        } else {
                            lv_sm_handle_unlock_req(sm, in);
                        }

                        if (!disable_sent) {
                            out->request_inv_disable = true;
                        }
                        const bool timed_out =
                            ((uint32_t)(in->now_ms - enter_ms) >= SAFETY_T_SHUTDOWN_MS);
                        if (in->inv_is_disabled || timed_out) {
                            safety_sm3_write_bool(&sm->shutdown_timed_out_sm3, (!in->inv_is_disabled));
                            safety_sm3_write(&sm->state_sm3, (uint32_t)SAFETY_STATE_STANDBY_LV_OFF);
                            lv_sm_set_lv_cmd(sm, lv_cmd, false, in->now_ms);
                            safety_sm3_write(&sm->state_enter_ms_sm3, in->now_ms);
                            safety_sm3_write(&sm->vbat_oor_count_sm3, 0u);
                            out->request_inv_disable = false;
                        }
                    }
                    break;
                }

                case SAFETY_STATE_FAULT_OFF: {
                    const uint32_t flt_common = lv_sm_collect_faults(sm, in, false, false, false, &sub_ram_ok);
                    lv_sm_step_fault_off(sm, in, faults, flt_common, init_valid, grace_expired);
                    break;
                }

                default: {
                    /* ED-01: Mandatory invalid-state recovery -> PD3=0, FAULT_OFF, INTERNAL, withhold IWDG */
                    lv_sm_enter_fault(sm, lv_cmd, faults, SAFETY_FAULT_INTERNAL, in->now_ms);
                    out->invalid_state_hit = true;
                    break;
                }
            }

            out->ram_ok = sub_ram_ok && (!out->invalid_state_hit);
            out->lv_cmd = lv_sm_get_lv_cmd(sm);
        }
    }
}
