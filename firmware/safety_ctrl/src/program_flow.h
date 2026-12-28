#ifndef PROGRAM_FLOW_H
#define PROGRAM_FLOW_H

#include <stdbool.h>
#include <stdint.h>
#include "safety_ram_sm3.h"

/*
 * UM2331 CPU_SM_1: Seeded running 32-bit program-flow signature (ED-13, ED-23, ED-30).
 * 7 unconditional gated checkpoints (indices 0..6), ending at PF_STEP_WDG_EVAL.
 * RO snapshot publication happens AFTER signature verification and IWDG decision.
 */
#define PF_STEP_COUNT      (7u)
#define PF_SEED            (0x5A3C96E1u)
#define PF_EXPECTED_FINAL  (0x7E40688Au)

typedef enum {
    PF_STEP_CYCLE_BEGIN   = 0u,
    PF_STEP_SAMPLE_INPUTS = 1u,
    PF_STEP_DRAIN_QUEUES  = 2u,
    PF_STEP_SM_FAULT_EVAL = 3u,
    PF_STEP_SM_TRANSITION = 4u,
    PF_STEP_APPLY_OUTPUT  = 5u,
    PF_STEP_WDG_EVAL      = 6u
} pf_step_t;

typedef struct {
    safety_sm3_u32_t sig_sm3;
} program_flow_t;

void program_flow_init(program_flow_t *pf);
void program_flow_mark(program_flow_t *pf, pf_step_t step);
bool program_flow_verify_and_reset(program_flow_t *pf);

#endif /* PROGRAM_FLOW_H */
