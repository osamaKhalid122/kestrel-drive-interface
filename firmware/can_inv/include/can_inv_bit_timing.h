/*
 * KDI-1 WP4 CAN: FDCAN nominal bit-timing table (classic CAN, 16 tq per bit).
 *
 * Citations:
 *   - RM0468 Rev 3 section 61.4.4 (p.2528-2529): tq = (NBRP + 1) * tfdcan_tq_ck;
 *     tBS1 = tq * (NTSEG1 + 1); tBS2 = tq * (NTSEG2 + 1); SYNC_SEG = 1 tq;
 *     BS1 programmable 1..16 tq, BS2 1..8 tq, SJW 1..4 tq.
 *   - RM0468 Rev 3 section 61.5.7 (p.2571): FDCAN_NBTP layout
 *       NSJW[6:0] bits 31:25, NBRP[8:0] bits 24:16, NTSEG1[7:0] bits 15:8,
 *       NTSEG2[6:0] bits 6:0; bit time 4..81 tq; "NSJW should be smaller than NTSEG2".
 *     NBTP writable only while CCCR.INIT and CCCR.CCE are set.
 *   - RM0468 Rev 3 section 61.7.2 (p.2628-2629): CAN CCU CCFG.BCC = 1 bypasses the
 *     clock calibration unit; CDIV = 0000 divides by 1, so fdcan_tq_ck = fdcan_ker_ck.
 *   - Architecture v1.5 section 2: fdcan_ker_ck = 80 MHz pll2_q_ck (FDCANSEL = 0b10).
 *   - Architecture v1.5 section 14: classic CAN, default 500 kbit/s, 87.5 % sample point,
 *     NBRP=9, NTSEG1=12, NTSEG2=1, NSJW=0; other rates use the same 16 tq layout.
 *   - Contract can_inv_if.h CD-05: 125k, 250k, 500k (default), 1000k.
 */
#ifndef KDI1_CAN_INV_BIT_TIMING_H
#define KDI1_CAN_INV_BIT_TIMING_H

#include <stdbool.h>
#include <stdint.h>

/* Kernel clock the table is derived for (architecture v1.5 section 2). */
#define CAN_INV_KERNEL_CLOCK_HZ     (80000000u)

/* Fixed 16 tq layout shared by every supported rate (architecture v1.5 section 14). */
#define CAN_INV_TQ_PER_BIT          (16u)
#define CAN_INV_NTSEG1              (12u) /* BS1 = 13 tq */
#define CAN_INV_NTSEG2              (1u)  /* BS2 = 2 tq  */
#define CAN_INV_NSJW                (0u)  /* SJW = 1 tq  */

/* Sample point in per-mille: (1 + 13) / 16 = 87.5 % (architecture v1.5 section 14). */
#define CAN_INV_SAMPLE_POINT_PERMILLE (875u)

/* NBTP field positions (RM0468 Rev 3 section 61.5.7). */
#define CAN_INV_NBTP_NSJW_POS       (25u)
#define CAN_INV_NBTP_NBRP_POS       (16u)
#define CAN_INV_NBTP_NTSEG1_POS     (8u)
#define CAN_INV_NBTP_NTSEG2_POS     (0u)

typedef struct {
    uint32_t bitrate_bps;
    uint32_t nbtp;     /* Packed FDCAN_NBTP value. */
    uint16_t nbrp;     /* Programmed prescaler field (divisor - 1). */
    uint8_t  ntseg1;
    uint8_t  ntseg2;
    uint8_t  nsjw;
} can_inv_bit_timing_t;

/* Look up the timing entry for bitrate_bps. Returns false (and leaves *out untouched)
 * for NULL out or an unsupported bitrate. */
bool can_inv_bit_timing_lookup(uint32_t bitrate_bps, can_inv_bit_timing_t *out);

/* Compute the nominal bitrate from programmed fields:
 * ker_hz / ((nbrp + 1) * (ntseg1 + ntseg2 + 3)). Returns 0 if the divisor is 0 or
 * ker_hz does not divide exactly. */
uint32_t can_inv_bit_timing_bitrate_hz(uint32_t ker_hz, uint16_t nbrp,
                                       uint8_t ntseg1, uint8_t ntseg2);

/* Compute the sample point in per-mille: 1000 * (ntseg1 + 2) / (ntseg1 + ntseg2 + 3).
 * Returns 0 if the bit length is 0. */
uint32_t can_inv_bit_timing_sample_point_permille(uint8_t ntseg1, uint8_t ntseg2);

/* Number of supported table entries. */
uint32_t can_inv_bit_timing_count(void);

/* Entry by index (0 .. count-1). Returns false for out-of-range index or NULL out. */
bool can_inv_bit_timing_entry(uint32_t index, can_inv_bit_timing_t *out);

#endif /* KDI1_CAN_INV_BIT_TIMING_H */
