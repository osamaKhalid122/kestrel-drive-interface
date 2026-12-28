#include "safety_ram_sm3.h"

/* DEV-005: Compiler barrier prevents -O2 from eliding val/inv consistency reads */
#define SAFETY_COMPILER_BARRIER() __asm__ volatile("" ::: "memory")

void safety_sm3_write(safety_sm3_u32_t *var, uint32_t val)
{
    if (var != NULL) {
        var->val = val;
        SAFETY_COMPILER_BARRIER();
        var->inv = ~val;
    }
}

bool safety_sm3_read(const safety_sm3_u32_t *var, uint32_t *out_val)
{
    bool ok = false;

    if ((var != NULL) && (out_val != NULL)) {
        const uint32_t v = var->val;
        SAFETY_COMPILER_BARRIER();
        const uint32_t n = var->inv;

        if ((v ^ n) == 0xFFFFFFFFu) {
            *out_val = v;
            ok = true;
        }
    }
    return ok;
}

void safety_sm3_read_acc(const safety_sm3_u32_t *var, uint32_t *out_val, bool *ok_acc)
{
    /* WP2-FR-07: Explicit NULL guard on internal out-pointer */
    if (ok_acc != NULL) {
        if (!safety_sm3_read(var, out_val)) {
            *ok_acc = false;
        }
    }
}

void safety_sm3_write_bool(safety_sm3_u32_t *var, bool val)
{
    safety_sm3_write(var, val ? SAFETY_BOOL_TRUE : SAFETY_BOOL_FALSE);
}

bool safety_sm3_read_bool(const safety_sm3_u32_t *var, bool *out_val)
{
    bool ok = false;
    uint32_t raw = 0u;

    /* WP2-ED-26: Must satisfy (v ^ inv) == 0xFFFFFFFFu AND canonical TRUE/FALSE */
    if ((out_val != NULL) && safety_sm3_read(var, &raw)) {
        if (raw == SAFETY_BOOL_TRUE) {
            *out_val = true;
            ok = true;
        } else if (raw == SAFETY_BOOL_FALSE) {
            *out_val = false;
            ok = true;
        } else {
            /* Non-canonical value -> RAM corruption fault */
            ok = false;
        }
    }
    return ok;
}

void safety_sm3_read_bool_acc(const safety_sm3_u32_t *var, bool *out_val, bool *ok_acc)
{
    /* WP2-FR-07: Explicit NULL guard on internal out-pointer */
    if (ok_acc != NULL) {
        if (!safety_sm3_read_bool(var, out_val)) {
            *ok_acc = false;
        }
    }
}

uint32_t safety_crc32(const uint8_t *data, size_t len)
{
    uint32_t crc = 0xFFFFFFFFu;

    if (data != NULL) {
        size_t i;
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
