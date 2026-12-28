/*
 * KDI-1 WP4 CAN: host-test fakes for WP1 bsp_pd2, WP2 safety_ctrl and the
 * supervision check-in observation. Host tests only; never linked on target.
 */
#ifndef KDI1_WP4_HOST_STUBS_H
#define KDI1_WP4_HOST_STUBS_H

#include <stdbool.h>
#include <stdint.h>

#include "safety_ctrl.h"

void     wp4_stub_reset(void);
void     wp4_stub_set_safety_state(safety_state_t st);
uint32_t wp4_stub_pd2_write_count(void);
uint32_t wp4_stub_pd2_reject_count(void);
void     wp4_stub_pd2_force_reject(bool reject);
uint32_t wp4_stub_checkin_count(void);
uint32_t wp4_stub_last_checkin_seq(void);
uint32_t wp4_stub_checkin_reject_count(void);

void     wp4_stub_set_scheduler_started(bool started);
void     wp4_stub_set_delay_hook(void (*hook)(void));
uint32_t wp4_stub_disable_request_count(void);
void     wp4_stub_advance_tick(uint32_t ms);
/* safety_ctrl_get_status().unlocked fake; reset default true. */
void     wp4_stub_set_unlocked(bool unlocked);
/* Calls of the WP1 bsp_fdcan_shutdown() hook since reset. */
uint32_t wp4_stub_shutdown_count(void);
/* Host-test only: call hook once, after the Nth successful queue receive. */
void     wp4_stub_set_queue_recv_hook(void (*hook)(void), uint32_t after_recvs);
uint32_t wp4_stub_queue_count(void);

/* Token the fake WP7 accepts for the can_inv safety slot. */
#define WP4_STUB_CAN_INV_TOKEN (0x43414E49u)

#endif /* KDI1_WP4_HOST_STUBS_H */
