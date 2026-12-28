#ifndef KDI1_HOST_WP1_WP2_STUBS_H
#define KDI1_HOST_WP1_WP2_STUBS_H

#include <stdbool.h>
#include <stdint.h>

#include "osal.h"
#include "safety_ctrl.h"
#include "supervision_app.h"

#define HOST_VERDICT_Q_DEPTH (4u)

void host_stubs_reset(void);

/* OSAL stub helpers */
void host_osal_set_scheduler_started(bool started);
void host_osal_set_current_task(osal_task_handle_t h);
void host_osal_set_tick_ms(uint32_t ms);
void host_osal_set_task_create_fail(bool fail);
void host_osal_set_delay_ticks_limit(uint32_t max_calls);
uint32_t host_osal_get_delay_calls(void);

/* WP2 safety_ctrl stub helpers */
void host_safety_ctrl_set_sequence(uint32_t seq);
void host_safety_ctrl_set_state(safety_state_t state);
void host_safety_ctrl_set_status(const safety_status_t *st);

/* WP1 verdict queue stub helpers */
bool host_verdict_q_push(const supervision_verdict_t *v);
bool host_verdict_q_pop(supervision_verdict_t *out);
uint32_t host_verdict_q_count(void);
void host_verdict_q_set_full(bool full);

/* WP1 LED & BSP stub helpers */
void host_led_set(supervision_led_id_t led, bool on);
bool host_led_get(supervision_led_id_t led);
uint32_t host_led_call_count(void);

void host_bsp_set_reset_reason(const supervision_reset_reason_t *rr);
void host_bsp_set_ext_gpio_raw(uint32_t raw);
void host_bsp_set_uptime_ms(uint32_t ms);
supervision_reset_reason_t host_bsp_get_reset_reason(void);
uint32_t host_bsp_get_ext_gpio_raw(void);
uint32_t host_bsp_get_uptime_ms(void);

/* WP7-03 fake SVC & ISR stub helpers */
void host_svc_set_in_isr(bool in_isr);
bool host_svc_in_isr(void);
uint32_t host_svc_safety_calls(void);
uint32_t host_svc_qm_calls(void);
uint32_t host_svc_snap_calls(void);
void host_svc_set_snap_fail(bool fail);
bool host_svc_read_priv_snapshot_trampoline(supervision_priv_snapshot_t *out);
supervision_status_t host_svc_checkin_safety_trampoline(supervision_handle_t handle,
                                                        uint32_t seq,
                                                        uint32_t now_ms);
supervision_status_t host_svc_checkin_qm_trampoline(supervision_qm_task_id_t task_id,
                                                    uint32_t seq,
                                                    uint32_t now_ms);

/* AC-W7-01 gross SYSCLK-vs-LSI clock plausibility stub */
void host_clk_set_plausible(bool ok);
bool host_clk_check_sysclk_vs_lsi(void);

#endif /* KDI1_HOST_WP1_WP2_STUBS_H */
