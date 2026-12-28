#ifndef KDI1_BSP_SVC_H
#define KDI1_BSP_SVC_H

#include <stdbool.h>
#include <stdint.h>

/*
 * KDI-1 WP1 FreeRTOS-MPU Privileged SVC Gateway Interface (Ruling L-26 R2)
 *
 * Citations:
 *   - Vendored FreeRTOS-Kernel V11.3.3 (third_party/freertos/):
 *       * include/mpu_syscall_numbers.h:103 — NUM_SYSTEM_CALLS = 70 (imm 0..69 -> vSystemCallEnter)
 *       * portable/GCC/ARM_CM4_MPU/portmacro.h:263-266 — portSVC_START_SCHEDULER=100,
 *         YIELD=101, RAISE_PRIVILEGE=102, SYSTEM_CALL_EXIT=103
 *       * portable/GCC/ARM_CM4_MPU/port.c:395-417 — vPortSVCHandler routing
 *       * portable/GCC/ARM_CM4_MPU/port.c:519 — vSVCHandler_C default drops unknown IDs
 *   - Lead ruling L-26 (R2): BSP SVC IDs live at 0xC0..0xC9 (Safety/Board) and
 *     0xD0..0xD9 (ETH/MDIO/DMA), strictly above NUM_SYSTEM_CALLS and portSVC_SYSTEM_CALL_EXIT,
 *     and <= 0xFF (static-asserted against vendored headers in src/bsp_svc.c).
 *   - PM0253 Section 4.4 / Table 15: SVCall exception (vector 11).
 *   - Lead ruling ask-kdk6b5 (WP2-L6-01 binding): BSP_SVC_ID_LV_OUTPUT_VERIFY = 0xCAu,
 *     GPIO_SM_0 read-back for unprivileged safety_ctrl (arg0: 0=expected OFF, 1=expected ON;
 *     returns BSP_SVC_OK_TRUE on match, BSP_SVC_OK on mismatch, BSP_SVC_ERR_CALLER if
 *     unauthorized, BSP_SVC_ERR_BAD_ARG if arg0 > 1u; safety_ctrl caller only).
 */

typedef enum {
    /* Safety & Board Control (0xC0..0xC9, Ruling L-26 R2) */
    BSP_SVC_ID_LV_OUTPUT_SET              = 0xC0u, /* arg0: 0=OFF, 1=ON (safety_ctrl only) */
    BSP_SVC_ID_IWDG_REFRESH               = 0xC1u, /* arg0: unused (safety_ctrl only) */
    BSP_SVC_ID_PD2_CAN_STB                = 0xC2u, /* arg0: 0=normal, 1=standby (can_inv only) */
    BSP_SVC_ID_PD2_CAN_STB_GET            = 0xC3u, /* arg0: unused; returns OK(LOW) / OK_TRUE(HIGH) */
    BSP_SVC_ID_LED_SET                    = 0xC4u, /* arg0: (led << 1) | on (monitor only) */
    BSP_SVC_ID_STATUS_IN_GET              = 0xC5u, /* arg0: bsp_status_in_t (0..2); returns OK/OK_TRUE */
    BSP_SVC_ID_RESET_REASON_GET           = 0xC6u, /* arg0: unused; latched RCC_RSR via read_u32 */
    BSP_SVC_ID_SUPERVISION_CHECKIN_SAFETY = 0xC7u, /* WP7 privileged safety check-in (ask-2zuzoa) */
    BSP_SVC_ID_SUPERVISION_CHECKIN_QM     = 0xC8u, /* WP7 privileged QM check-in (ask-2zuzoa) */
    BSP_SVC_ID_FDCAN_SHUTDOWN             = 0xC9u, /* Clear FDCAN1 NVIC ICER then RCC_APB1HENR.FDCANEN */
    BSP_SVC_ID_LV_OUTPUT_VERIFY           = 0xCAu, /* arg0: 0=exp OFF, 1=exp ON; returns OK_TRUE/OK (safety_ctrl only) */

    /* Privileged ETH / MDIO / PB0 / SRAM1+2 DMA Gateways (0xD0..0xD9, IR-WP5-01, Ruling L-26 R2) */
    BSP_SVC_ID_ETH_MDIO_READ              = 0xD0u,
    BSP_SVC_ID_ETH_MDIO_WRITE             = 0xD1u,
    BSP_SVC_ID_ETH_PHY_RST_ASSERT         = 0xD2u,
    BSP_SVC_ID_ETH_PHY_RST_RELEASE        = 0xD3u,
    BSP_SVC_ID_ETH_PHY_RST_IS_REL         = 0xD4u,
    BSP_SVC_ID_ETH_MAC_READ               = 0xD5u,
    BSP_SVC_ID_ETH_MAC_WRITE              = 0xD6u,
    BSP_SVC_ID_ETH_DMA_DESC_READ          = 0xD7u,
    BSP_SVC_ID_ETH_DMA_DESC_WRITE         = 0xD8u,
    BSP_SVC_ID_ETH_INT_FLAG_TAKE          = 0xD9u
} bsp_svc_id_t;

typedef enum {
    BSP_SVC_OK          = 0u, /* Success (or boolean false for GET services) */
    BSP_SVC_ERR_CALLER  = 1u, /* Calling task not authorized (or ISR/handler mode rejected) */
    BSP_SVC_ERR_BAD_ID  = 2u, /* Unknown / out-of-range raw SVC gateway ID */
    BSP_SVC_ERR_BAD_ARG = 3u, /* Invalid argument value */
    BSP_SVC_OK_TRUE     = 4u  /* Success with boolean true result for GET services */
} bsp_svc_status_t;

/* Frozen board status LED identifiers (PE5, PE6; pinmap.md Section 1) */
typedef enum {
    BSP_LED_HEARTBEAT = 0u, /* PE5, active high */
    BSP_LED_CAN_ACT   = 1u  /* PE6, active high */
} bsp_led_t;

/* Frozen external status input identifiers (PE2..PE4; pinmap.md Section 1, inputs only) */
typedef enum {
    BSP_STATUS_IN_EXT_GPIO_0 = 0u, /* PE2 */
    BSP_STATUS_IN_EXT_GPIO_1 = 1u, /* PE3 */
    BSP_STATUS_IN_EXT_GPIO_2 = 2u  /* PE4 */
} bsp_status_in_t;

typedef uint32_t (*bsp_svc_sup_safety_fn_t)(const void *caller_handle,
                                            bool in_isr,
                                            uint32_t slot_token,
                                            uint32_t seq,
                                            uint32_t now_ms);

typedef uint32_t (*bsp_svc_sup_qm_fn_t)(const void *caller_handle,
                                        bool in_isr,
                                        uint32_t qm_task_id,
                                        uint32_t seq,
                                        uint32_t now_ms);

/*
 * L-27 Task-Side Unprivileged SVC Stubs (src/bsp_svc_stubs.S on M7, src/bsp_svc_stubs_host.c on host).
 * ABI: r0=a0, r1=a1, r2=a2, r3=out (handler writes status->frame[0], val->frame[1], never touches *out).
 */
bsp_svc_status_t bsp_svc_trap_lv_output_set(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t *out);
bsp_svc_status_t bsp_svc_trap_iwdg_refresh(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t *out);
bsp_svc_status_t bsp_svc_trap_pd2_can_stb(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t *out);
bsp_svc_status_t bsp_svc_trap_pd2_can_stb_get(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t *out);
bsp_svc_status_t bsp_svc_trap_led_set(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t *out);
bsp_svc_status_t bsp_svc_trap_status_in_get(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t *out);
bsp_svc_status_t bsp_svc_trap_reset_reason_get(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t *out);
bsp_svc_status_t bsp_svc_trap_supervision_checkin_safety(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t *out);
bsp_svc_status_t bsp_svc_trap_supervision_checkin_qm(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t *out);
bsp_svc_status_t bsp_svc_trap_fdcan_shutdown(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t *out);
bsp_svc_status_t bsp_svc_trap_lv_output_verify(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t *out);
bsp_svc_status_t bsp_svc_trap_eth_mdio_read(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t *out);
bsp_svc_status_t bsp_svc_trap_eth_mdio_write(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t *out);
bsp_svc_status_t bsp_svc_trap_eth_phy_rst_assert(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t *out);
bsp_svc_status_t bsp_svc_trap_eth_phy_rst_release(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t *out);
bsp_svc_status_t bsp_svc_trap_eth_phy_rst_is_rel(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t *out);
bsp_svc_status_t bsp_svc_trap_eth_mac_read(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t *out);
bsp_svc_status_t bsp_svc_trap_eth_mac_write(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t *out);
bsp_svc_status_t bsp_svc_trap_eth_dma_desc_read(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t *out);
bsp_svc_status_t bsp_svc_trap_eth_dma_desc_write(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t *out);
bsp_svc_status_t bsp_svc_trap_eth_int_flag_take(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t *out);

bsp_svc_status_t bsp_svc_call(bsp_svc_id_t id, uint32_t arg0);
bsp_svc_status_t bsp_svc_read_u32(bsp_svc_id_t id, uint32_t arg0, uint32_t *out_val);
bsp_svc_status_t bsp_svc_dispatch(const void *caller_handle, uint32_t id, uint32_t arg0);

/*
 * Privileged C entry invoked by naked SVC_Handler (bsp_rtos_port.c) for non-kernel SVC IDs.
 * Enforces P2-07 handler-mode rejection via EXC_RETURN bit 2 (0 = MSP / handler mode)
 * and writes bsp_svc_status_t into stacked_frame[0] (r0) and out_val into stacked_frame[1] (r1).
 */
void bsp_svc_trap_dispatch(uint32_t *stacked_frame, uint8_t svc_imm, uint32_t exc_return);

/* Frozen PE5/PE6 LED & PE2..PE4 status input gateways (CI-703) */
bsp_svc_status_t bsp_led_set(bsp_led_t led, bool on);
bsp_svc_status_t bsp_status_in_get(bsp_status_in_t pin, bool *level);

/* Supervision SVC wrappers (Lead ask-2zuzoa) */
void bsp_svc_bind_supervision(bsp_svc_sup_safety_fn_t safety_fn, bsp_svc_sup_qm_fn_t qm_fn);
void bsp_svc_set_isr_context(bool in_isr);
bsp_svc_status_t bsp_svc_supervision_checkin_safety(uint32_t slot_token,
                                                    uint32_t seq,
                                                    uint32_t now_ms,
                                                    uint32_t *out_sup_status);
bsp_svc_status_t bsp_svc_supervision_checkin_qm(uint32_t qm_task_id,
                                                uint32_t seq,
                                                uint32_t now_ms,
                                                uint32_t *out_sup_status);

/*
 * Privileged, idempotent FDCAN1 shutdown SVC (Lead ask-ufvzbz, WP4 INIT timeout fail-safe).
 * Citations:
 *   - PM0253 Sec 4.3.3: NVIC_ICER0=0xE000E180, NVIC_ICER1=0xE000E184.
 *   - RM0468 Rev 3 Sec 19.1.2 Table 154: FDCAN1_IT0=IRQ19 (p.733), FDCAN1_IT1=IRQ21 (p.733),
 *     FDCAN_CAL=IRQ63 (p.735).
 *   - RM0468 Rev 3 Sec 8.7.45 Table 68 p.445: RCC_APB1HENR=0x580244EC, bit 8 FDCANEN.
 */
#define BSP_NVIC_ICER0_ADDR           (0xE000E180u)
#define BSP_FDCAN1_NVIC_ICER0_Msk     (0x00280000u)
#define BSP_FDCAN_CAL_NVIC_ICER1_Msk  (0x80000000u)
#define BSP_RCC_APB1HENR_ADDR         (0x580244ECu)
#define BSP_RCC_APB1HENR_FDCANEN_Msk  (0x00000100u)

void bsp_svc_bind_fdcan_shutdown_regs(volatile uint32_t *nvic_icer, volatile uint32_t *rcc_apb1henr);
void bsp_fdcan_shutdown(void);

/* ETH caller binding & authorization check for bsp_eth.c (IR-WP5-01) */
void bsp_svc_bind_eth_caller(const void *eth_net_handle);
bsp_svc_status_t bsp_svc_authorize_eth(uint32_t raw_svc_id);

#if (defined(KDI1_TEST_HOOKS) || defined(KDI1_PLATFORM_TEST_HOOKS)) && defined(BUILD_PROFILE_RELEASE)
#error "WP1-P2-06: Test hook defines (KDI1_TEST_HOOKS / KDI1_PLATFORM_TEST_HOOKS) are forbidden in RELEASE builds"
#endif

#endif /* KDI1_BSP_SVC_H */
