#ifndef SAFETY_CTRL_INTERNAL_H
#define SAFETY_CTRL_INTERNAL_H

#include <stdbool.h>

/* ED-19: safety_ctrl_step() is internal (included only by safety_ctrl_task.c and host tests) */
void safety_ctrl_step(void);

#ifdef SAFETY_CTRL_TEST_HOOKS
/* ED-16 / WP2-FR-02: Controlled host fault-injection seam for RAM_SM_3 / seqlock / invalid-state / flow MCDC */
void safety_ctrl_test_corrupt_seq(void);
void safety_ctrl_test_corrupt_wg(void);
void safety_ctrl_test_corrupt_wg_last_refresh(void);
void safety_ctrl_test_corrupt_sm(void);
void safety_ctrl_test_corrupt_cfg(void);
void safety_ctrl_test_corrupt_pf(void);
void safety_ctrl_test_corrupt_vbat_sm3(void);
void safety_ctrl_test_corrupt_vbat_seq_sm3(void);
void safety_ctrl_test_corrupt_rt_st_sm3(void);
#if (SAFETY_CTRL_BOARD_REV_D != 0)
void safety_ctrl_test_corrupt_plaus_sm3(void);
#endif
void safety_ctrl_test_inject_invalid_state(void);
void safety_ctrl_test_set_snap_seq_odd(bool odd);
void safety_ctrl_test_set_snap_tear(bool tear);
void safety_ctrl_test_set_snap_tear_left(uint32_t n);
void safety_ctrl_test_clear_snap_attempts(void);
uint32_t safety_ctrl_test_snap_attempts(void);
#endif

#endif /* SAFETY_CTRL_INTERNAL_H */
