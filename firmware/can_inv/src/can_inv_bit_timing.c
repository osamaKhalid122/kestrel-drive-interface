/*
 * KDI-1 WP4 CAN: FDCAN nominal bit-timing table. See can_inv_bit_timing.h for citations.
 *
 * Derivation (80 MHz kernel clock, 16 tq per bit, BS1 = 13 tq, BS2 = 2 tq, SJW = 1 tq):
 *   prescaler = 80e6 / (bitrate * 16); NBRP = prescaler - 1
 *   125 kbit/s : 80e6 / 2.000e6 = 40 -> NBRP = 39   NBTP = 0x0027 0C01
 *   250 kbit/s : 80e6 / 4.000e6 = 20 -> NBRP = 19   NBTP = 0x0013 0C01
 *   500 kbit/s : 80e6 / 8.000e6 = 10 -> NBRP =  9   NBTP = 0x0009 0C01 (architecture v1.5 section 14)
 *  1000 kbit/s : 80e6 / 16.00e6 =  5 -> NBRP =  4   NBTP = 0x0004 0C01
 *   NTSEG1 = 12 -> bits 15:8 = 0x0C00; NTSEG2 = 1 -> bits 6:0 = 0x01; NSJW = 0.
 *   All values are inside the RM0468 section 61.4.4 / 61.5.7 limits
 *   (bit time 4..81 tq, BS1 1..16, BS2 1..8, SJW 1..4, NBRP 0..511, SJW 1 < BS2 2).
 */
#include "can_inv_bit_timing.h"

#include <stddef.h>

#define CAN_INV_TIMING_TABLE_LEN (4u)

/* Pack an NBTP value from its fields (RM0468 Rev 3 section 61.5.7 bit positions). */
#define CAN_INV_NBTP_PACK(nbrp_)                                              \
    (((uint32_t)CAN_INV_NSJW << CAN_INV_NBTP_NSJW_POS) |                       \
     ((uint32_t)(nbrp_) << CAN_INV_NBTP_NBRP_POS) |                            \
     ((uint32_t)CAN_INV_NTSEG1 << CAN_INV_NBTP_NTSEG1_POS) |                   \
     ((uint32_t)CAN_INV_NTSEG2 << CAN_INV_NBTP_NTSEG2_POS))

static const can_inv_bit_timing_t s_timing_table[CAN_INV_TIMING_TABLE_LEN] = {
    { 125000u,  CAN_INV_NBTP_PACK(39u), 39u, (uint8_t)CAN_INV_NTSEG1, (uint8_t)CAN_INV_NTSEG2, (uint8_t)CAN_INV_NSJW },
    { 250000u,  CAN_INV_NBTP_PACK(19u), 19u, (uint8_t)CAN_INV_NTSEG1, (uint8_t)CAN_INV_NTSEG2, (uint8_t)CAN_INV_NSJW },
    { 500000u,  CAN_INV_NBTP_PACK(9u),   9u, (uint8_t)CAN_INV_NTSEG1, (uint8_t)CAN_INV_NTSEG2, (uint8_t)CAN_INV_NSJW },
    { 1000000u, CAN_INV_NBTP_PACK(4u),   4u, (uint8_t)CAN_INV_NTSEG1, (uint8_t)CAN_INV_NTSEG2, (uint8_t)CAN_INV_NSJW }
};

#define CAN_INV_TIMING_TABLE_COUNT (sizeof(s_timing_table) / sizeof(s_timing_table[0]))
_Static_assert(CAN_INV_TIMING_TABLE_COUNT == 4u, "timing table has 4 entries");
_Static_assert(CAN_INV_TIMING_TABLE_COUNT == CAN_INV_TIMING_TABLE_LEN, "table count matches CAN_INV_TIMING_TABLE_LEN");

bool can_inv_bit_timing_lookup(uint32_t bitrate_bps, can_inv_bit_timing_t *out)
{
    bool found = false;

    if (out != NULL) {
        for (uint32_t i = 0u; i < CAN_INV_TIMING_TABLE_COUNT; i++) {
            if ((!found) && (s_timing_table[i].bitrate_bps == bitrate_bps)) {
                *out = s_timing_table[i];
                found = true;
            }
        }
    }
    return found;
}

uint32_t can_inv_bit_timing_bitrate_hz(uint32_t ker_hz, uint16_t nbrp,
                                       uint8_t ntseg1, uint8_t ntseg2)
{
    uint32_t result = 0u;
    /* tq per bit = Sync(1) + BS1(NTSEG1 + 1) + BS2(NTSEG2 + 1) = NTSEG1 + NTSEG2 + 3 */
    const uint32_t tq_per_bit = (uint32_t)ntseg1 + (uint32_t)ntseg2 + 3u;
    const uint32_t clocks_per_bit = ((uint32_t)nbrp + 1u) * tq_per_bit;

    /* clocks_per_bit >= 1 * 3, so it is never 0. */
    if ((ker_hz % clocks_per_bit) == 0u) {
        result = ker_hz / clocks_per_bit;
    }
    return result;
}

uint32_t can_inv_bit_timing_sample_point_permille(uint8_t ntseg1, uint8_t ntseg2)
{
    uint32_t result = 0u;
    const uint32_t tq_per_bit = (uint32_t)ntseg1 + (uint32_t)ntseg2 + 3u;
    const uint32_t before_sp = (uint32_t)ntseg1 + 2u;

    /* tq_per_bit >= 3, so it is never 0. */
    result = (before_sp * 1000u) / tq_per_bit;
    return result;
}

uint32_t can_inv_bit_timing_count(void)
{
    return CAN_INV_TIMING_TABLE_LEN;
}

bool can_inv_bit_timing_entry(uint32_t index, can_inv_bit_timing_t *out)
{
    bool ok = false;

    if ((out != NULL) && (index < CAN_INV_TIMING_TABLE_LEN)) {
        *out = s_timing_table[index];
        ok = true;
    }
    return ok;
}

/* Phase A consistency checks: the table layout constants are the ones the
 * derivation in the header comment uses (architecture v1.5 section 14). */
_Static_assert(CAN_INV_TQ_PER_BIT == (1u + (CAN_INV_NTSEG1 + 1u) + (CAN_INV_NTSEG2 + 1u)),
               "16 tq per bit");
_Static_assert(CAN_INV_SAMPLE_POINT_PERMILLE ==
               (((CAN_INV_NTSEG1 + 2u) * 1000u) / CAN_INV_TQ_PER_BIT), "87.5 % sample point");
_Static_assert(CAN_INV_KERNEL_CLOCK_HZ == 80000000u, "80 MHz pll2_q_ck");
