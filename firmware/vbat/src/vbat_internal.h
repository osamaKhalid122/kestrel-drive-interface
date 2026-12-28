#ifndef KDI1_VBAT_INTERNAL_H
#define KDI1_VBAT_INTERNAL_H

#include <stdbool.h>
#include <stdint.h>
#include "vbat.h"

/* Safety snapshot payload (vbat_if view). */
typedef struct {
    uint32_t mv;
    uint32_t sample_seq;
    uint32_t stamp_ms;
    bool     valid;
    bool     io_ok;
} vbat_safety_data_t;

/* Scaling (vbat_scale.c) */
bool vbat_scale_vdda_mv(uint16_t vrefint_cal, uint16_t vrefint_raw, uint32_t *vdda_mv);
bool vbat_scale_pin_to_rail_mv(uint16_t raw, uint16_t vrefint_cal, uint16_t vrefint_raw,
                               uint32_t gain_ppm, uint32_t *out_mv);

/* Single-writer seqlock helpers (vbat_snapshot.c). Writer increments seq to odd, then even. */
void vbat_seq_write_begin(volatile uint32_t *seq);
void vbat_seq_write_end(volatile uint32_t *seq);
bool vbat_seq_read_begin(const volatile uint32_t *seq, uint32_t *start);
bool vbat_seq_read_retry(const volatile uint32_t *seq, uint32_t start);

#define VBAT_SEQLOCK_MAX_TRIES (4u)

/* Host-test hooks only (never defined in target or RELEASE builds). */
#if defined(KDI1_TEST_HOOKS) && defined(BUILD_PROFILE_RELEASE)
#error "KDI1_TEST_HOOKS must not be defined in RELEASE builds"
#endif
/* The shared gate sanitizer stage (ci/scripts/kdi1_sanitizer_stage.py) still passes the
 * former name VBAT_TEST_HOOKS. Treat it as the same host-test define, with the same guard. */
#if defined(VBAT_TEST_HOOKS) && defined(BUILD_PROFILE_RELEASE)
#error "VBAT_TEST_HOOKS must not be defined in RELEASE builds"
#endif
#if defined(KDI1_TEST_HOOKS) || defined(VBAT_TEST_HOOKS)
void vbat_test_set_sample_seq(uint32_t seq);
void vbat_test_force_safety_seq(uint32_t seq);
void vbat_test_force_tel_seq(uint32_t seq);
void vbat_test_set_tear_safety(uint32_t n);
void vbat_test_set_tear_tel(uint32_t n);
void vbat_test_set_awd_count(uint32_t c);
void vbat_test_set_tear_cal(uint32_t n);
void vbat_test_force_cal_seq(uint32_t seq);
void vbat_test_force_cal_gain(uint32_t g);
#if (KDI1_BOARD_REV_D != 0)
void vbat_test_force_revd_seq(uint32_t seq);
#endif
#if (KDI1_BOARD_REV_D != 0)
void vbat_test_set_tear_revd(uint32_t n);
#endif
#endif

#endif /* KDI1_VBAT_INTERNAL_H */
