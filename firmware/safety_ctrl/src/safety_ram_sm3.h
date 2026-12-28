#ifndef SAFETY_RAM_SM3_H
#define SAFETY_RAM_SM3_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/*
 * UM2331 RAM_SM_3 (variable + bitwise inverse) with volatile fields and
 * compiler barriers to prevent -O2 dead-check elision (DEV-005).
 *
 * WP2-ED-26 / Lead ruling:
 *   Asymmetric canonical boolean encoding (Hamming distance 16, neither is
 *   the bitwise complement of the other, so a word swap cannot flip FALSE
 *   into TRUE):
 *     SAFETY_BOOL_TRUE  = 0xA5A55A5Au (inv = 0x5A5AA5A5u)
 *     SAFETY_BOOL_FALSE = 0x3C3CC3C3u (inv = 0xC3C33C3Cu)
 */
#define SAFETY_BOOL_TRUE   (0xA5A55A5Au)
#define SAFETY_BOOL_FALSE  (0x3C3CC3C3u)

typedef struct {
    volatile uint32_t val;
    volatile uint32_t inv;
} safety_sm3_u32_t;

void     safety_sm3_write(safety_sm3_u32_t *var, uint32_t val);
bool     safety_sm3_read(const safety_sm3_u32_t *var, uint32_t *out_val);
void     safety_sm3_read_acc(const safety_sm3_u32_t *var, uint32_t *out_val, bool *ok_acc);
void     safety_sm3_write_bool(safety_sm3_u32_t *var, bool val);
bool     safety_sm3_read_bool(const safety_sm3_u32_t *var, bool *out_val);
void     safety_sm3_read_bool_acc(const safety_sm3_u32_t *var, bool *out_val, bool *ok_acc);
uint32_t safety_crc32(const uint8_t *data, size_t len);

#endif /* SAFETY_RAM_SM3_H */
