#ifndef KDI1_SVC_RAM_SM3_H
#define KDI1_SVC_RAM_SM3_H

/**
 * @file svc_ram_sm3.h
 * @brief UM2331 RAM_SM_3 (variable + bitwise inverse) & memory barrier helpers for WP7.
 *
 * Uses frozen Contracts v1.2 canonical boolean encoding directly from supervision_if.h:
 *   SUPERVISION_PASS_ENC_TRUE  = 0xA5A55A5Au
 *   SUPERVISION_PASS_ENC_FALSE = 0x3C3CC3C3u
 */

#include <stdbool.h>
#include <stdint.h>

#include "supervision_if.h"

typedef struct {
    volatile uint32_t val;
    volatile uint32_t inv;
} svc_sm3_u32_t;

void svc_sm3_write(svc_sm3_u32_t *var, uint32_t val);
bool svc_sm3_read(const svc_sm3_u32_t *var, uint32_t *out_val);
void svc_sm3_read_acc(const svc_sm3_u32_t *var, uint32_t *out_val, bool *ok_acc);
void svc_sm3_write_bool(svc_sm3_u32_t *var, bool val);
void svc_sm3_read_bool_acc(const svc_sm3_u32_t *var, bool *out_val, bool *ok_acc);
void svc_sm3_compiler_barrier(void);
void svc_sm3_dmb(void);

#endif /* KDI1_SVC_RAM_SM3_H */
