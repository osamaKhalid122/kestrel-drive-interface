#include "program_flow.h"
#include <stddef.h>

static uint32_t pf_rotl5(uint32_t x)
{
    return (uint32_t)((x << 5u) | (x >> 27u));
}

void program_flow_init(program_flow_t *pf)
{
    if (pf != NULL) {
        safety_sm3_write(&pf->sig_sm3, PF_SEED);
    }
}

void program_flow_mark(program_flow_t *pf, pf_step_t step)
{
    /* MISRA Rule 8.9: block-scope LUT used only by program_flow_mark */
    static const uint32_t k_pf_magic[PF_STEP_COUNT] = {
        0x1D4B7A23u, /* PF_STEP_CYCLE_BEGIN   */
        0xE2964F5Cu, /* PF_STEP_SAMPLE_INPUTS */
        0x3B8E1C69u, /* PF_STEP_DRAIN_QUEUES  */
        0xC471A9B2u, /* PF_STEP_SM_FAULT_EVAL */
        0x69D253E4u, /* PF_STEP_SM_TRANSITION */
        0x962DAC1Bu, /* PF_STEP_APPLY_OUTPUT  */
        0x4F83E59Au  /* PF_STEP_WDG_EVAL      */
    };

    if (pf != NULL) {
        uint32_t cur = 0u;
        const bool ok = safety_sm3_read(&pf->sig_sm3, &cur);

        /* WP2-ED-30: Bounds-check step; poison signature on out-of-range step */
        if (ok && ((uint32_t)step < PF_STEP_COUNT)) {
            const uint32_t next = pf_rotl5(cur) ^ k_pf_magic[(uint32_t)step];
            safety_sm3_write(&pf->sig_sm3, next);
        } else {
            safety_sm3_write(&pf->sig_sm3, 0x00000000u);
        }
    }
}

bool program_flow_verify_and_reset(program_flow_t *pf)
{
    bool valid = false;

    if (pf != NULL) {
        uint32_t cur = 0u;
        if (safety_sm3_read(&pf->sig_sm3, &cur) && (cur == PF_EXPECTED_FINAL)) {
            valid = true;
        }
        safety_sm3_write(&pf->sig_sm3, PF_SEED);
    }
    return valid;
}
