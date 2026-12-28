#include "svc_ram_sm3.h"

#include <stddef.h>

void svc_sm3_compiler_barrier(void)
{
    /* DEV-702: Compiler memory barrier prevents -O2 dead-check elision on SM3 reads */
    __asm__ volatile ("" ::: "memory");
}

void svc_sm3_dmb(void)
{
    /* DEV-702 / WP7-10: ARMv7E-M DMB on Cortex-M7 seqlock writer/reader boundaries */
#if defined(__ARM_ARCH)
    __asm__ volatile ("dmb" ::: "memory");
#else
    __asm__ volatile ("" ::: "memory");
#endif
}

void svc_sm3_write(svc_sm3_u32_t *var, uint32_t val)
{
    if (var != NULL) {
        var->val = val;
        svc_sm3_compiler_barrier();
        var->inv = ~val;
        svc_sm3_compiler_barrier();
    }
}

bool svc_sm3_read(const svc_sm3_u32_t *var, uint32_t *out_val)
{
    bool ok = false;

    if ((var != NULL) && (out_val != NULL)) {
        const uint32_t v = var->val;
        svc_sm3_compiler_barrier();
        const uint32_t i = var->inv;

        if ((v ^ i) == 0xFFFFFFFFu) {
            *out_val = v;
            ok = true;
        } else {
            *out_val = 0u;
        }
    }
    return ok;
}

void svc_sm3_read_acc(const svc_sm3_u32_t *var, uint32_t *out_val, bool *ok_acc)
{
    if (ok_acc != NULL) {
        if (!svc_sm3_read(var, out_val)) {
            *ok_acc = false;
        }
    }
}

void svc_sm3_write_bool(svc_sm3_u32_t *var, bool val)
{
    const uint32_t enc = val ? SUPERVISION_PASS_ENC_TRUE : SUPERVISION_PASS_ENC_FALSE;
    svc_sm3_write(var, enc);
}

void svc_sm3_read_bool_acc(const svc_sm3_u32_t *var, bool *out_val, bool *ok_acc)
{
    if ((out_val != NULL) && (ok_acc != NULL)) {
        uint32_t raw = 0u;
        if (svc_sm3_read(var, &raw)) {
            if (raw == SUPERVISION_PASS_ENC_TRUE) {
                *out_val = true;
            } else if (raw == SUPERVISION_PASS_ENC_FALSE) {
                *out_val = false;
            } else {
                *out_val = false;
                *ok_acc = false;
            }
        } else {
            *out_val = false;
            *ok_acc = false;
        }
    }
}
