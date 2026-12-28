/*
 * KDI-1 WP4 CAN: host model controls for the FDCAN hardware fake. Host tests only.
 */
#ifndef KDI1_FDCAN_HW_HOST_H
#if defined(CAN_INV_HOST_TEST) && defined(BUILD_PROFILE_RELEASE)
#error "CAN_INV_HOST_TEST hooks must not be compiled in a RELEASE build"
#endif
#define KDI1_FDCAN_HW_HOST_H

#include <stdbool.h>
#include <stdint.h>

#include "can_inv_codec.h"

#define FDCAN_HOST_TX_LOG (64u)

void     fdcan_host_reset(void);
uint32_t fdcan_host_reg(uint32_t addr);
void     fdcan_host_set_bus_off(bool bus_off);
void     fdcan_host_set_error_counts(uint8_t tec, uint8_t rec);
void     fdcan_host_rx_push(const can_inv_frame_t *f);
uint32_t fdcan_host_tx_log_count(void);
bool     fdcan_host_tx_log_get(uint32_t index, can_inv_frame_t *out);
uint32_t fdcan_host_tx_log_id_count(uint32_t id);
void     fdcan_host_tx_set_full(bool full);
void     fdcan_host_init_stuck(uint32_t polls, bool never);
/* CCCR reads since fdcan_host_reset(): lets a test count INIT poll iterations. */
uint32_t fdcan_host_cccr_read_count(void);
void     fdcan_host_set_rx_fill_raw(uint32_t fill);
/* Host-test only: call hook once, after the Nth Rx FIFO 0 acknowledge. */
void     fdcan_host_set_rx_ack_hook(void (*hook)(void), uint32_t after_acks);
uint32_t fdcan_host_rx_fill(void);

/* Write counters for privileged-only registers (WP4-08): RCC_APB1HENR, NVIC_ISER0, CCU. */
uint32_t fdcan_host_rcc_write_count(void);
uint32_t fdcan_host_nvic_write_count(void);
uint32_t fdcan_host_ccu_write_count(void);

#endif /* KDI1_FDCAN_HW_HOST_H */
void     fdcan_host_set_init_bit(bool init);
