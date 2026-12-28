#include <stddef.h>
#include <string.h>

#include "vbat_internal.h"
#include "vbat_if.h"
#include "vbat_telemetry_if.h"
#include "revd_if.h"
#include "safety_ctrl.h"
#include "osal.h"

/* WP3-14: WP3 state in one named section; WP1 places it in an MPU region aligned to its size. */
#define VBAT_STATE __attribute__((section(".kdi1_vbat_state"), aligned(32)))

/* ---------------- calibration state (WP3-02) ----------------
 * Written by the task (vbat_init, vbat_telemetry_set_cal), read by the EOS ISR.
 * Published through its own single-writer seqlock; s_cal_gen increments on every change
 * so the ISR can drop the median history that was scaled with the old gain. */
typedef struct {
    uint32_t gain_ppm;
    uint32_t gen;
    bool     calibrated;
} vbat_cal_state_t;
static volatile uint32_t VBAT_STATE s_cal_seq;
static vbat_cal_state_t  VBAT_STATE s_cal;

/* ---------------- safety median-of-3 ---------------- */
static uint32_t VBAT_STATE s_hist[3];
static uint32_t VBAT_STATE s_hist_count;
static uint32_t VBAT_STATE s_sample_seq;

/* ---------------- telemetry EMA (telemetry only, never read by safety path) ---- */
static uint32_t VBAT_STATE s_ema_mv;
static bool     VBAT_STATE s_ema_init;
/* EMA weight 1/4 per 50 Hz sample. UNVERIFIED: architecture section 9 does not fix the EMA constant. */
#define VBAT_EMA_SHIFT (2u)

/* ---------------- snapshots ---------------- */
static volatile uint32_t  VBAT_STATE s_safety_seq;
static vbat_safety_data_t VBAT_STATE s_safety;
static volatile uint32_t  VBAT_STATE s_tel_seq;
static vbat_telemetry_snapshot_t VBAT_STATE s_tel;

/* Sticky AWD count lives only inside the seqlocked telemetry snapshot (WP3-10).
 * Rev D status lives only inside the seqlocked telemetry snapshot plus s_revd (WP3-02). */
#if (KDI1_BOARD_REV_D != 0)
typedef struct {
    uint32_t pa6_ms;
    bool     pa6_seen;
    bool     pd5_seen;
    bool     pa6_ok;
    bool     pd5_ok;
    bool     pd5_active;
} vbat_revd_state_t;
static volatile uint32_t  VBAT_STATE s_revd_seq;
static vbat_revd_state_t  VBAT_STATE s_revd;
#endif

/* Last calibration generation applied by the ISR (ISR-private). */
static uint32_t VBAT_STATE s_applied_cal_gen;

#if defined(KDI1_TEST_HOOKS) || defined(VBAT_TEST_HOOKS)
/* Counted tear hooks (WP3-L-03): tear exactly the next N consistent-read attempts of one seqlock. */
static uint32_t s_tear_safety;
static uint32_t s_tear_tel;
static uint32_t s_tear_cal;
#if (KDI1_BOARD_REV_D != 0)
static uint32_t s_tear_revd;
#endif

static bool tear_take(uint32_t *left)
{
    bool tear = false;
    if (*left != 0u) {
        *left = *left - 1u;
        tear = true;
    }
    return tear;
}
#endif

static bool read_cal(vbat_cal_state_t *out)
{
    bool got = false;
    uint32_t tries;
    out->gain_ppm = VBAT_TEL_GAIN_NOMINAL_PPM;
    out->gen = 0u;
    out->calibrated = false;
    for (tries = 0u; tries < VBAT_SEQLOCK_MAX_TRIES; tries++) {
        uint32_t start = 0u;
        if (vbat_seq_read_begin(&s_cal_seq, &start)) {
            *out = s_cal;
#if defined(KDI1_TEST_HOOKS) || defined(VBAT_TEST_HOOKS)
            if (tear_take(&s_tear_cal)) { s_cal_seq += 2u; }
#endif
            if (!vbat_seq_read_retry(&s_cal_seq, start)) {
                got = true;
                break;
            }
        }
    }
    return got;
}

static void publish_cal(uint32_t gain_ppm, bool calibrated)
{
    vbat_seq_write_begin(&s_cal_seq);
    s_cal.gain_ppm = gain_ppm;
    s_cal.calibrated = calibrated;
    s_cal.gen = s_cal.gen + 1u;
    vbat_seq_write_end(&s_cal_seq);
}

static uint32_t median3(uint32_t a, uint32_t b, uint32_t c)
{
    uint32_t m;
    if (((a >= b) && (a <= c)) || ((a >= c) && (a <= b))) {
        m = a;
    } else if (((b >= a) && (b <= c)) || ((b >= c) && (b <= a))) {
        m = b;
    } else {
        m = c;
    }
    return m;
}

#if defined(KDI1_TEST_HOOKS) || defined(VBAT_TEST_HOOKS)
void vbat_test_set_tear_safety(uint32_t n) { s_tear_safety = n; }
void vbat_test_set_tear_tel(uint32_t n) { s_tear_tel = n; }
void vbat_test_set_tear_cal(uint32_t n) { s_tear_cal = n; }
#if (KDI1_BOARD_REV_D != 0)
void vbat_test_set_tear_revd(uint32_t n) { s_tear_revd = n; }
#endif
void vbat_test_force_cal_seq(uint32_t seq) { s_cal_seq = seq; }
void vbat_test_force_cal_gain(uint32_t g) { s_cal.gain_ppm = g; }
#if (KDI1_BOARD_REV_D != 0)
void vbat_test_force_revd_seq(uint32_t seq) { s_revd_seq = seq; }
#endif
void vbat_test_set_awd_count(uint32_t c)
{
    vbat_seq_write_begin(&s_tel_seq);
    s_tel.awd_event_count = c;
    vbat_seq_write_end(&s_tel_seq);
}
#endif

static void publish_safety(const vbat_safety_data_t *d)
{
    vbat_seq_write_begin(&s_safety_seq);
    s_safety = *d;
    vbat_seq_write_end(&s_safety_seq);
}

static void publish_tel(const vbat_telemetry_snapshot_t *d)
{
    vbat_seq_write_begin(&s_tel_seq);
    s_tel = *d;
    vbat_seq_write_end(&s_tel_seq);
}

uint32_t vbat_crc32(const uint8_t *data, uint32_t len)
{
    uint32_t crc = 0xFFFFFFFFu;

    if (data != NULL) {
        uint32_t i;
        for (i = 0u; i < len; i++) {
            uint32_t bit;
            crc ^= (uint32_t)data[i];
            for (bit = 0u; bit < 8u; bit++) {
                if ((crc & 1u) != 0u) {
                    crc = (crc >> 1u) ^ 0xEDB88320u;
                } else {
                    crc >>= 1u;
                }
            }
        }
    }
    return ~crc;
}

/* Serialise the config block byte-by-byte (little-endian, matches the in-memory layout
 * on Cortex-M7 and the host) so the CRC does not depend on a pointer cast. */
static void put_u16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8u) & 0xFFu);
}

static void put_u32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8u) & 0xFFu);
    p[2] = (uint8_t)((v >> 16u) & 0xFFu);
    p[3] = (uint8_t)((v >> 24u) & 0xFFu);
}

/* WP3-L-04: copy bounds come from the field sizes, checked against the serialised layout. */
#define VBAT_CFG_HASH_COPY_LEN  ((uint32_t)sizeof(((const bsp_flash_cfg_block_t){0}).unlock_token_hash))
#define VBAT_CFG_RSVD1_COPY_LEN ((uint32_t)sizeof(((const bsp_flash_cfg_block_t){0}).rsvd1))
#define VBAT_CFG_HASH_OFF       ((uint32_t)offsetof(bsp_flash_cfg_block_t, unlock_token_hash))
#define VBAT_CFG_RSVD1_OFF      ((uint32_t)offsetof(bsp_flash_cfg_block_t, rsvd1))
_Static_assert(sizeof(((const bsp_flash_cfg_block_t){0}).unlock_token_hash) ==
               (offsetof(bsp_flash_cfg_block_t, rsvd1) - offsetof(bsp_flash_cfg_block_t, unlock_token_hash)),
               "unlock_token_hash copy length must match the serialised layout");
_Static_assert(sizeof(((const bsp_flash_cfg_block_t){0}).rsvd1) ==
               (offsetof(bsp_flash_cfg_block_t, crc32) - offsetof(bsp_flash_cfg_block_t, rsvd1)),
               "rsvd1 copy length must match the serialised layout");
_Static_assert(sizeof(((const bsp_flash_cfg_block_t){0}).unlock_token_hash) == 32u,
               "unlock_token_hash copy length must be 32");
_Static_assert(sizeof(((const bsp_flash_cfg_block_t){0}).rsvd1) == 8u,
               "rsvd1 copy length must be 8");
_Static_assert((offsetof(bsp_flash_cfg_block_t, unlock_token_hash) +
                sizeof(((const bsp_flash_cfg_block_t){0}).unlock_token_hash)) ==
               offsetof(bsp_flash_cfg_block_t, rsvd1),
               "rsvd1 must directly follow unlock_token_hash (hash +1 write lands on rsvd1[0] slot)");
_Static_assert((offsetof(bsp_flash_cfg_block_t, rsvd1) +
                sizeof(((const bsp_flash_cfg_block_t){0}).rsvd1)) ==
               offsetof(bsp_flash_cfg_block_t, crc32),
               "crc32 must directly follow rsvd1 (rsvd1 +1 write lands one past the image)");
_Static_assert(offsetof(bsp_flash_cfg_block_t, crc32) == 60u,
               "serialised CRC image must be 60 bytes");
_Static_assert((offsetof(bsp_flash_cfg_block_t, crc32) + sizeof(uint32_t)) == sizeof(bsp_flash_cfg_block_t),
               "crc32 must be the last field");

static bool cfg_crc_ok(const bsp_flash_cfg_block_t *cfg)
{
    uint8_t raw[60];
    uint32_t i;

    put_u32(&raw[0], cfg->magic);
    put_u16(&raw[4], cfg->version);
    put_u16(&raw[6], cfg->flags);
    put_u32(&raw[8], cfg->vbat_gain_ppm);
    put_u32(&raw[12], cfg->can_bitrate_bps);
    raw[16] = cfg->can_fd_enable;
    raw[17] = cfg->rsvd0[0];
    raw[18] = cfg->rsvd0[1];
    raw[19] = cfg->rsvd0[2];
    for (i = 0u; i < VBAT_CFG_HASH_COPY_LEN; i++) {
        raw[VBAT_CFG_HASH_OFF + i] = cfg->unlock_token_hash[i];
    }
    for (i = 0u; i < VBAT_CFG_RSVD1_COPY_LEN; i++) {
        raw[VBAT_CFG_RSVD1_OFF + i] = cfg->rsvd1[i];
    }
    return (vbat_crc32(raw, (uint32_t)sizeof(raw)) == cfg->crc32);
}

bool vbat_init(const bsp_flash_cfg_block_t *cfg)
{
    uint32_t gain = VBAT_TEL_GAIN_NOMINAL_PPM;
    bool cal_ok = false;
    s_hist[0] = 0u;
    s_hist[1] = 0u;
    s_hist[2] = 0u;
    s_hist_count = 0u;
    s_sample_seq = 0u;
    s_ema_mv = 0u;
    s_ema_init = false;
#if defined(KDI1_TEST_HOOKS) || defined(VBAT_TEST_HOOKS)
    s_tear_safety = 0u;
    s_tear_tel = 0u;
    s_tear_cal = 0u;
#if (KDI1_BOARD_REV_D != 0)
    s_tear_revd = 0u;
#endif
#endif
    s_safety_seq = 0u;
    s_tel_seq = 0u;
    s_cal_seq = 0u;
    s_applied_cal_gen = 0u;
    s_safety.mv = 0u;
    s_safety.sample_seq = 0u;
    s_safety.stamp_ms = 0u;
    s_safety.valid = false;
    s_safety.io_ok = false;
    (void)memset(&s_tel, 0, sizeof(s_tel));
    s_tel.gain_ppm = VBAT_TEL_GAIN_NOMINAL_PPM;
#if (KDI1_BOARD_REV_D != 0)
    s_revd_seq = 0u;
    (void)memset(&s_revd, 0, sizeof(s_revd));
#endif

    if (cfg != NULL) {
        if ((cfg->magic == BSP_FLASH_CFG_MAGIC) &&
            (cfg->version == BSP_FLASH_CFG_VERSION) &&
            cfg_crc_ok(cfg) &&
            ((cfg->flags & BSP_CFG_FLAG_VBAT_CAL_VALID) != 0u) &&
            (cfg->vbat_gain_ppm >= VBAT_TEL_GAIN_MIN_PPM) &&
            (cfg->vbat_gain_ppm <= VBAT_TEL_GAIN_MAX_PPM)) {
            gain = cfg->vbat_gain_ppm;
            cal_ok = true;
        }
    }
    s_cal.gain_ppm = gain;
    s_cal.calibrated = cal_ok;
    s_cal.gen = 1u;
    s_applied_cal_gen = 1u;
    s_tel.gain_ppm = gain;
    s_tel.calibrated = cal_ok;
    return cal_ok;
}

static void next_seq(void)
{
    if (s_sample_seq == UINT32_MAX) {
        s_sample_seq = 1u; /* 0u reserved for WP2 init (vbat_if.h) */
    } else {
        s_sample_seq++;
    }
}

bool vbat_on_scan(const vbat_scan_t *scan)
{
    bool produced = false;
    vbat_safety_data_t sd;
    vbat_telemetry_snapshot_t td;
    uint32_t vdda = 0u;
    uint32_t rail = 0u;
    bool scaled;

    if (scan != NULL) {
        vbat_cal_state_t cal;
        (void)read_cal(&cal);
        if (cal.gen != s_applied_cal_gen) {
            /* WP3-02: gain changed; history scaled with the old gain is discarded. */
            s_hist_count = 0u;
            s_applied_cal_gen = cal.gen;
        }
        sd.mv = s_safety.mv;
        sd.sample_seq = s_sample_seq;
        sd.stamp_ms = scan->now_ms;
        sd.valid = false;
        sd.io_ok = false;

        scaled = false;
        if (scan->adc_ok) {
            scaled = vbat_scale_vdda_mv(scan->vrefint_cal, scan->vrefint_raw, &vdda) &&
                     vbat_scale_pin_to_rail_mv(scan->pa0_raw, scan->vrefint_cal,
                                               scan->vrefint_raw, cal.gain_ppm, &rail);
        }

        if (scaled) {
            s_hist[0] = s_hist[1];
            s_hist[1] = s_hist[2];
            s_hist[2] = rail;
            if (s_hist_count < 3u) {
                s_hist_count++;
            }
            if (s_hist_count >= 3u) {
                const uint32_t med = median3(s_hist[0], s_hist[1], s_hist[2]);
                next_seq();
                sd.mv = med;
                sd.sample_seq = s_sample_seq;
                sd.valid = true;
                sd.io_ok = true;
                produced = true;

                if (!s_ema_init) {
                    s_ema_mv = rail;
                    s_ema_init = true;
                } else if (rail >= s_ema_mv) {
                    s_ema_mv = s_ema_mv + ((rail - s_ema_mv) >> VBAT_EMA_SHIFT);
                } else {
                    s_ema_mv = s_ema_mv - ((s_ema_mv - rail) >> VBAT_EMA_SHIFT);
                }
            }
        } else {
            /* Failed scan: safety output reports I/O error; history is kept. */
            sd.io_ok = false;
            sd.valid = false;
        }
        publish_safety(&sd);

        td = s_tel;
        td.vbat_median_mv = sd.mv;
        td.vbat_ema_mv = s_ema_mv;
        td.vdda_mv = vdda;
        td.gain_ppm = cal.gain_ppm;
        td.sample_seq = sd.sample_seq;
        td.valid = sd.valid;
        td.calibrated = cal.calibrated;
#if (KDI1_BOARD_REV_D != 0)
        {
            uint32_t lv_mv = 0u;
            bool lv_ok = false;
            if (scaled && scan->pa6_read_ok) {
                lv_ok = vbat_scale_pin_to_rail_mv(scan->pa6_raw, scan->vrefint_cal,
                                                  scan->vrefint_raw, cal.gain_ppm, &lv_mv);
            }
            vbat_revd_state_t rd = s_revd; /* ISR is the only writer */
            if (lv_ok) {
                rd.pa6_seen = true;
                rd.pa6_ok = true;
                rd.pa6_ms = scan->now_ms;
            } else {
                rd.pa6_ok = false;
            }
            if (scan->pd5_read_ok) {
                rd.pd5_seen = true;
                rd.pd5_ok = true;
                rd.pd5_active = scan->pd5_active;
            } else {
                rd.pd5_ok = false;
            }
            vbat_seq_write_begin(&s_revd_seq);
            s_revd = rd;
            vbat_seq_write_end(&s_revd_seq);
            td.lv_out_mv = lv_mv;
            td.lv_out_valid = lv_ok;
        }
#else
        td.lv_out_mv = 0u;
        td.lv_out_valid = false;
#endif
        publish_tel(&td);
    }
    return produced;
}

bool vbat_if_get_mv(uint32_t *mv, uint32_t *sample_seq, bool *valid)
{
    bool io_ok = false;
    uint32_t tries;
    vbat_safety_data_t d;

    d.mv = 0u;
    d.sample_seq = 0u;
    d.stamp_ms = 0u;
    d.valid = false;
    d.io_ok = false;

    if ((mv != NULL) && (sample_seq != NULL) && (valid != NULL)) {
        for (tries = 0u; tries < VBAT_SEQLOCK_MAX_TRIES; tries++) {
            uint32_t start = 0u;
            if (vbat_seq_read_begin(&s_safety_seq, &start)) {
                d = s_safety;
#if defined(KDI1_TEST_HOOKS) || defined(VBAT_TEST_HOOKS)
                if (tear_take(&s_tear_safety)) { s_safety_seq += 2u; }
#endif
                if (!vbat_seq_read_retry(&s_safety_seq, start)) {
                    io_ok = d.io_ok;
                    break;
                }
            }
        }
        *mv = d.mv;
        *sample_seq = d.sample_seq;
        *valid = d.valid; /* valid is set only together with io_ok */
    }
    return io_ok;
}

vbat_tel_status_t vbat_telemetry_get(vbat_telemetry_snapshot_t *out_snap)
{
    vbat_tel_status_t st = VBAT_TEL_ERR_PARAM;

    if (out_snap != NULL) {
        uint32_t tries;
        bool got = false;
        vbat_telemetry_snapshot_t d;
        (void)memset(&d, 0, sizeof(d));
        for (tries = 0u; tries < VBAT_SEQLOCK_MAX_TRIES; tries++) {
            uint32_t start = 0u;
            if (vbat_seq_read_begin(&s_tel_seq, &start)) {
                d = s_tel;
#if defined(KDI1_TEST_HOOKS) || defined(VBAT_TEST_HOOKS)
                if (tear_take(&s_tear_tel)) { s_tel_seq += 2u; }
#endif
                if (!vbat_seq_read_retry(&s_tel_seq, start)) {
                    got = true;
                    break;
                }
            }
        }
        if (got) {
            /* WP3-10: stamp_ms of the safety snapshot is the last scan time. */
            uint32_t stamp = 0u;
            uint32_t t2;
            bool stamp_ok = false;
            for (t2 = 0u; t2 < VBAT_SEQLOCK_MAX_TRIES; t2++) {
                uint32_t start = 0u;
                if (vbat_seq_read_begin(&s_safety_seq, &start)) {
                    stamp = s_safety.stamp_ms;
#if defined(KDI1_TEST_HOOKS) || defined(VBAT_TEST_HOOKS)
                    if (tear_take(&s_tear_safety)) { s_safety_seq += 2u; }
#endif
                    if (!vbat_seq_read_retry(&s_safety_seq, start)) {
                        stamp_ok = true;
                        break;
                    }
                }
            }
            const uint32_t age = (uint32_t)(osal_tick_ms() - stamp);
            if (!stamp_ok) {
                d.valid = false;
            }
            if (age > VBAT_STALE_LIMIT_MS) {
                d.valid = false;
            }
            *out_snap = d;
            st = VBAT_TEL_OK;
        } else {
            st = VBAT_TEL_ERR_NOT_READY;
        }
    }
    return st;
}

/* KC-02 / contracts v1.1 decision: calibration only while LV feed is off. */
static bool cal_state_allows(void)
{
    const safety_state_t st = safety_ctrl_get_state();
    return (st == SAFETY_STATE_SAFE_OFF) ||
           (st == SAFETY_STATE_STANDBY_LV_OFF) ||
           (st == SAFETY_STATE_FAULT_OFF);
}

vbat_tel_status_t vbat_telemetry_compute_cal(uint32_t reference_mv,
                                             uint32_t *out_gain_ppm)
{
    vbat_tel_status_t st = VBAT_TEL_OK;

    if ((out_gain_ppm == NULL) || (reference_mv == 0u)) {
        st = VBAT_TEL_ERR_PARAM;
    } else if (!cal_state_allows()) {
        st = VBAT_TEL_ERR_LV_NOT_OFF;
    } else {
        uint32_t mv = 0u;
        uint32_t seq = 0u;
        bool valid = false;
        vbat_cal_state_t cal;
        const bool io_ok = vbat_if_get_mv(&mv, &seq, &valid);
        const bool cal_ok = read_cal(&cal);
        /* valid is published only together with io_ok, so !io_ok covers !valid. */
        if ((!io_ok) || (mv == 0u) || (!cal_ok) || (cal.gain_ppm == 0u)) {
            st = VBAT_TEL_ERR_NOT_READY;
        } else {
        /* Current median may already include the active gain; undo it to get the nominal reading. */
        const uint64_t nominal = ((uint64_t)mv * (uint64_t)VBAT_TEL_GAIN_NOMINAL_PPM) /
                                 (uint64_t)cal.gain_ppm;
        if (nominal == 0u) {
            /* WP3-01: mv small relative to gain; avoid division by zero (CERT INT33-C). */
            st = VBAT_TEL_ERR_NOT_READY;
        } else {
        const uint64_t g = ((uint64_t)reference_mv * (uint64_t)VBAT_TEL_GAIN_NOMINAL_PPM) / nominal;
        if ((g < (uint64_t)VBAT_TEL_GAIN_MIN_PPM) || (g > (uint64_t)VBAT_TEL_GAIN_MAX_PPM)) {
            st = VBAT_TEL_ERR_OUT_OF_RANGE;
        } else {
            *out_gain_ppm = (uint32_t)g;
        }
        }
        }
    }
    return st;
}

vbat_tel_status_t vbat_telemetry_set_cal(uint32_t gain_ppm, bool calibrated)
{
    vbat_tel_status_t st = VBAT_TEL_OK;

    if (!cal_state_allows()) {
        st = VBAT_TEL_ERR_LV_NOT_OFF;
    } else if (!calibrated) {
        publish_cal(VBAT_TEL_GAIN_NOMINAL_PPM, false);
    } else if ((gain_ppm < VBAT_TEL_GAIN_MIN_PPM) || (gain_ppm > VBAT_TEL_GAIN_MAX_PPM)) {
        st = VBAT_TEL_ERR_OUT_OF_RANGE;
    } else {
        publish_cal(gain_ppm, true);
    }
    return st;
}

void vbat_on_awd_event(void)
{
    /* WP3-10: sticky count updated only inside the seqlocked telemetry snapshot.
     * Called from the ADC IRQ, the same context as vbat_on_scan (single writer). */
    vbat_seq_write_begin(&s_tel_seq);
    if (s_tel.awd_event_count < UINT32_MAX) {
        s_tel.awd_event_count = s_tel.awd_event_count + 1u;
    }
    vbat_seq_write_end(&s_tel_seq);
}

/*
 * AWD1 threshold. Raw 12-bit code = Vpin / VDDA * 4095,
 * Vpin = vbat_limit * 51 / 1051.
 * RM0468 Rev 3 Table 233: at 12-bit resolution the comparison uses DATA[15:4],0000 and
 * LTR1[3:0]/HTR1[3:0] must be 0000, so the register value is code << 4.
 * Thresholds are relative to VDDA; the caller supplies the current VDDA estimate.
 */
bool vbat_awd_threshold_reg(uint32_t vbat_limit_mv, uint32_t vdda_mv, uint32_t *out_reg)
{
    bool ok = false;

    if (out_reg != NULL) {
        *out_reg = 0u;
        if (vdda_mv != 0u) {
            const uint64_t num = (uint64_t)vbat_limit_mv * (uint64_t)VBAT_DIVIDER_DEN *
                                 (uint64_t)VBAT_ADC_FULL_SCALE_12B;
            const uint64_t den = (uint64_t)VBAT_DIVIDER_NUM * (uint64_t)vdda_mv;
            const uint64_t code = (num + (den / 2u)) / den;
            if (code <= (uint64_t)VBAT_ADC_FULL_SCALE_12B) {
                *out_reg = (uint32_t)code << 4u;
                ok = true;
            }
        }
    }
    return ok;
}

#if (KDI1_BOARD_REV_D != 0)
static bool read_revd(vbat_revd_state_t *out)
{
    bool got = false;
    uint32_t tries;
    (void)memset(out, 0, sizeof(*out));
    for (tries = 0u; tries < VBAT_SEQLOCK_MAX_TRIES; tries++) {
        uint32_t start = 0u;
        if (vbat_seq_read_begin(&s_revd_seq, &start)) {
            *out = s_revd;
#if defined(KDI1_TEST_HOOKS) || defined(VBAT_TEST_HOOKS)
            if (tear_take(&s_tear_revd)) { s_revd_seq += 2u; }
#endif
            if (!vbat_seq_read_retry(&s_revd_seq, start)) {
                got = true;
                break;
            }
        }
    }
    return got;
}

bool revd_if_available(void)
{
    bool avail = false;
    vbat_revd_state_t rd;

    if (read_revd(&rd) && rd.pa6_seen && rd.pd5_seen && rd.pa6_ok && rd.pd5_ok) {
        const uint32_t age = (uint32_t)(osal_tick_ms() - rd.pa6_ms);
        avail = (age <= VBAT_STALE_LIMIT_MS);
    }
    return avail;
}

bool revd_if_lv_readback_on(bool *on, bool *valid)
{
    /* Retired boolean (Lead ruling ask-exd4nw): WP3 makes no LV on/off decision, so this
     * call is fail-safe and never reports a valid state. Returning *valid = true with
     * *on = false would read as "confirmed OFF" and could mask an LV stuck-on.
     * Consumers must use vbat_telemetry_get(): lv_out_mv, lv_out_valid, sample_seq.
     * See the contract issue in docs/design_note.md (LV boolean, for contracts v1.3). */
    if (on != NULL) {
        *on = false;
    }
    if (valid != NULL) {
        *valid = false;
    }
    return false;
}

bool ov_fault_if_active(bool *active)
{
    bool io_ok = false;

    if (active != NULL) {
        vbat_revd_state_t rd;
        if (read_revd(&rd)) {
            *active = rd.pd5_active;
            io_ok = rd.pd5_ok;
        }
    }
    return io_ok;
}
#else
bool revd_if_available(void)
{
    return false;
}

bool revd_if_lv_readback_on(bool *on, bool *valid)
{
    if (on != NULL) {
        *on = false;
    }
    if (valid != NULL) {
        *valid = false;
    }
    return false;
}

bool ov_fault_if_active(bool *active)
{
    if (active != NULL) {
        *active = false;
    }
    return false;
}
#endif

#if defined(KDI1_TEST_HOOKS) || defined(VBAT_TEST_HOOKS)
void vbat_test_set_sample_seq(uint32_t seq)
{
    s_sample_seq = seq;
}

void vbat_test_force_safety_seq(uint32_t seq)
{
    s_safety_seq = seq;
}

void vbat_test_force_tel_seq(uint32_t seq)
{
    s_tel_seq = seq;
}
#endif
