/*
 * KDI-1 WP4 CAN: FDCAN1 driver. See drv_fdcan.h for citations.
 * Register access goes only through fdcan_hw_read32()/fdcan_hw_write32().
 */
#include "drv_fdcan.h"

#include <stddef.h>
#include <string.h>

#include "fdcan_hw.h"
#include "wp4_bsp_deps.h"

/* RX payload zeroing bound is the data member size (BL-SAN). */
_Static_assert((sizeof(((can_inv_frame_t){0}).data) / sizeof(((can_inv_frame_t){0}).data[0])) == 8u,
               "classic payload is 8 bytes");

/* Register offsets (RM0468 Rev 3 section 61.5 register descriptions). */
#define REG_CCCR    (0x0018u)
#define REG_NBTP    (0x001Cu)
#define REG_ECR     (0x0040u)
#define REG_PSR     (0x0044u)
#define REG_IR      (0x0050u)
#define REG_IE      (0x0054u)
#define REG_ILS     (0x0058u)
#define REG_ILE     (0x005Cu)
#define REG_GFC     (0x0080u)
#define REG_SIDFC   (0x0084u)
#define REG_RXF0C   (0x00A0u)
#define REG_RXF0S   (0x00A4u)
#define REG_RXF0A   (0x00A8u)
#define REG_TXBC    (0x00C0u)
#define REG_TXFQS   (0x00C4u)
#define REG_TXBAR   (0x00D0u)
#define CCU_CCFG    (0x0004u)

#define PSR_BO_Msk      (0x00000080u) /* bit 7 */
#define IR_RF0N_Msk     (0x00000001u) /* bit 0 */
#define IR_BO_Msk       (0x02000000u) /* bit 25 */
#define ILS_BOL_Msk     (0x02000000u) /* bit 25: BO on interrupt line 1 */
#define ILE_EINT0_Msk   (0x00000001u)
#define ILE_EINT1_Msk   (0x00000002u)
#define RXF0S_F0GI_Pos  (8u)
#define RXF0S_F0FL_Msk  (0x7Fu)
#define TXFQS_TFQPI_Pos (16u)
#define TXFQS_TFQPI_Msk (0x1Fu)
#define TXFQS_TFQF_Msk  (0x00200000u) /* bit 21 */
#define CCU_BCC_Msk     (0x00000040u) /* bit 6 */
#define CCU_CDIV_Msk    (0x000F0000u) /* bits 19:16 */

/* Message RAM layout (word offsets from the message RAM base, 61.4.2):
 * Rx FIFO 0: 16 elements x 4 words (classic 8-byte element, RXESC reset 000 = 8 bytes)
 * Tx FIFO:    4 elements x 4 words, starting after Rx FIFO 0. */
#define MRAM_RX_ELEMS   (16u)
#define MRAM_TX_ELEMS   (4u)
#define MRAM_ELEM_WORDS (4u)
#define MRAM_TX_START_W (MRAM_RX_ELEMS * MRAM_ELEM_WORDS)

/* Bounded wait for CCCR.INIT read-back (61.5.6 note). Poll count is a design choice,
 * UNVERIFIED against a measured synchronisation time. */
#define INIT_POLL_LIMIT (100000u)

static bool     s_tx_allowed = false;
/* Latched FDCAN INIT handshake timeout (Lead bring-up condition). Cleared only by reset. */
static bool     s_drv_hw_fault = false;
#if defined(CAN_INV_HOST_TEST) && defined(BUILD_PROFILE_RELEASE)
#error "CAN_INV_HOST_TEST hooks must not be compiled in a RELEASE build"
#endif
#if defined(CAN_INV_HOST_TEST)
static uint32_t s_host_tx_allow_true_calls = 0u;
static uint32_t s_host_send_calls = 0u;
#endif
static uint32_t s_tx_count = 0u;
/* Per-standard-ID count of frames accepted by the TX path (WP4-03). */
#define TX_ID_SLOTS (2048u)
static uint32_t s_tx_id_count[TX_ID_SLOTS];

static uint32_t rd(uint32_t base, uint32_t off)
{
    return fdcan_hw_read32(base + off);
}

static void wr(uint32_t base, uint32_t off, uint32_t value)
{
    fdcan_hw_write32(base + off, value);
}

static bool wait_init(bool want_set)
{
    uint32_t polls = 0u;
    bool done = false;

    while ((!done) && (polls < INIT_POLL_LIMIT)) {
        bool is_set = (rd(FDCAN_HW_FDCAN1_BASE, REG_CCCR) & DRV_FDCAN_CCCR_INIT_Msk) != 0u;
        done = (is_set == want_set);
        polls++;
    }
    return done;
}

static bool enter_init(void)
{
    uint32_t cccr = rd(FDCAN_HW_FDCAN1_BASE, REG_CCCR);

    wr(FDCAN_HW_FDCAN1_BASE, REG_CCCR, cccr | DRV_FDCAN_CCCR_INIT_Msk);
    return wait_init(true);
}

/* Fail-safe reaction to an INIT handshake timeout in either direction (Lead ruling):
 * 1. TX gating: the driver TX path stays blocked.
 * 2. Attempt CCCR.INIT = 1 so the peripheral stops taking part in the bus.
 * 3. Ask WP1 bsp_fdcan_shutdown() to clear the FDCAN1 NVIC enables and then FDCANEN
 *    (privileged, idempotent SVC; WP4 writes neither NVIC nor RCC to shut down).
 * The fault latches until reset. */
static void latch_hw_fault(void)
{
    uint32_t cccr;

    s_tx_allowed = false;
    cccr = rd(FDCAN_HW_FDCAN1_BASE, REG_CCCR);
    wr(FDCAN_HW_FDCAN1_BASE, REG_CCCR, cccr | DRV_FDCAN_CCCR_INIT_Msk);
    bsp_fdcan_shutdown();
    s_drv_hw_fault = true;
}

/* Privileged, one-time, pre-scheduler FDCAN1 bring-up (called from WP1 app_init.c):
 * RCC_APB1HENR.FDCANEN, NVIC FDCAN1_IT0/IT1, CAN CCU, message RAM layout and full
 * FDCAN1 configuration. Either INIT handshake timeout latches the HW fault. */
drv_fdcan_status_t drv_fdcan_hw_init(const can_inv_bit_timing_t *timing, bool monitoring)
{
    drv_fdcan_status_t st = DRV_FDCAN_ERR_PARAM;

    if (s_drv_hw_fault) {
        /* Latched: never reconfigure or rejoin the bus after an INIT timeout. */
        st = DRV_FDCAN_ERR_HW_TIMEOUT;
    } else if (timing != NULL) {
        s_tx_allowed = false;
        s_tx_count = 0u;
        (void)memset(s_tx_id_count, 0, sizeof(s_tx_id_count));

        /* FDCAN peripheral clock enable (RCC_APB1HENR bit 8). Privileged pre-scheduler. */
        fdcan_hw_write32(FDCAN_HW_RCC_APB1HENR,
                         fdcan_hw_read32(FDCAN_HW_RCC_APB1HENR) | FDCAN_HW_RCC_FDCANEN);
        /* NVIC enable FDCAN1_IT0 (position 19) and FDCAN1_IT1 (position 21). */
        fdcan_hw_write32(FDCAN_HW_NVIC_ISER0,
                         (1uL << FDCAN_HW_IRQ_IT0) | (1uL << FDCAN_HW_IRQ_IT1));

        if (!enter_init()) {
            latch_hw_fault();
            st = DRV_FDCAN_ERR_HW_TIMEOUT;
        } else {
            wr(FDCAN_HW_FDCAN1_BASE, REG_CCCR,
               rd(FDCAN_HW_FDCAN1_BASE, REG_CCCR) | DRV_FDCAN_CCCR_CCE_Msk);

            /* CCU bypass: BCC = 1, CDIV = 0000 (divide by 1). Privileged only (CCU). */
            uint32_t ccfg = rd(FDCAN_HW_CCU_BASE, CCU_CCFG);
            ccfg = (ccfg & ~CCU_CDIV_Msk) | CCU_BCC_Msk;
            wr(FDCAN_HW_CCU_BASE, CCU_CCFG, ccfg);

            wr(FDCAN_HW_FDCAN1_BASE, REG_NBTP, timing->nbtp);

            /* Accept all standard frames into Rx FIFO 0 (ANFS = 00), reject extended
             * (ANFE = 10) and remote frames (RRFS = RRFE = 1). No filter list (LSS = 0). */
            wr(FDCAN_HW_FDCAN1_BASE, REG_SIDFC, 0u);
            wr(FDCAN_HW_FDCAN1_BASE, REG_GFC, (0x2u << 2) | 0x2u | 0x1u);

            /* Rx FIFO 0: start word 0, 16 elements, blocking mode (F0OM = 0). */
            wr(FDCAN_HW_FDCAN1_BASE, REG_RXF0C, (uint32_t)MRAM_RX_ELEMS << 16);
            /* Tx FIFO only: NDTB = 0, TFQM = 0, TFQS = 4 (ES0491 2.22.2). */
            wr(FDCAN_HW_FDCAN1_BASE, REG_TXBC,
               ((uint32_t)MRAM_TX_ELEMS << 24) | (MRAM_TX_START_W * 4u));

            uint32_t cccr = rd(FDCAN_HW_FDCAN1_BASE, REG_CCCR);
            cccr &= ~(DRV_FDCAN_CCCR_ASM_Msk | DRV_FDCAN_CCCR_FDOE_Msk | DRV_FDCAN_CCCR_MON_Msk);
            if (monitoring) {
                cccr |= DRV_FDCAN_CCCR_MON_Msk;
            }
            wr(FDCAN_HW_FDCAN1_BASE, REG_CCCR, cccr);

            /* Interrupts: RF0N on line 0, BO on line 1. */
            wr(FDCAN_HW_FDCAN1_BASE, REG_IR, IR_RF0N_Msk | IR_BO_Msk);
            wr(FDCAN_HW_FDCAN1_BASE, REG_IE, IR_RF0N_Msk | IR_BO_Msk);
            wr(FDCAN_HW_FDCAN1_BASE, REG_ILS, ILS_BOL_Msk);
            wr(FDCAN_HW_FDCAN1_BASE, REG_ILE, ILE_EINT0_Msk | ILE_EINT1_Msk);

            wr(FDCAN_HW_FDCAN1_BASE, REG_CCCR,
               rd(FDCAN_HW_FDCAN1_BASE, REG_CCCR) & ~DRV_FDCAN_CCCR_INIT_Msk);
            if (wait_init(false)) {
                st = DRV_FDCAN_OK;
            } else {
                latch_hw_fault();
                st = DRV_FDCAN_ERR_HW_TIMEOUT;
            }
        }
    } else {
        /* NULL timing: DRV_FDCAN_ERR_PARAM. */
    }
    return st;
}

/* Runtime bit-timing reconfigure from the can_inv task (WP4-08). Touches FDCAN1
 * registers only: CCCR (INIT, CCE, MON) and NBTP. Never RCC, NVIC, the CCU or
 * message RAM. DBTP is not written: CAN FD is disabled in v1. Filters, FIFO layout
 * and interrupt enables stay as drv_fdcan_hw_init() left them. */
drv_fdcan_status_t drv_fdcan_reconfigure(const can_inv_bit_timing_t *timing, bool monitoring)
{
    drv_fdcan_status_t st = DRV_FDCAN_ERR_PARAM;

    if (s_drv_hw_fault) {
        /* Latched: never reconfigure or rejoin the bus after an INIT timeout. */
        st = DRV_FDCAN_ERR_HW_TIMEOUT;
    } else if (timing != NULL) {
        s_tx_allowed = false;

        if (!enter_init()) {
            latch_hw_fault();
            st = DRV_FDCAN_ERR_HW_TIMEOUT;
        } else {
            uint32_t cccr;

            wr(FDCAN_HW_FDCAN1_BASE, REG_CCCR,
               rd(FDCAN_HW_FDCAN1_BASE, REG_CCCR) | DRV_FDCAN_CCCR_CCE_Msk);
            wr(FDCAN_HW_FDCAN1_BASE, REG_NBTP, timing->nbtp);

            cccr = rd(FDCAN_HW_FDCAN1_BASE, REG_CCCR);
            if (monitoring) {
                cccr |= DRV_FDCAN_CCCR_MON_Msk;
            } else {
                cccr &= ~DRV_FDCAN_CCCR_MON_Msk;
            }
            wr(FDCAN_HW_FDCAN1_BASE, REG_CCCR, cccr);

            wr(FDCAN_HW_FDCAN1_BASE, REG_CCCR,
               rd(FDCAN_HW_FDCAN1_BASE, REG_CCCR) & ~DRV_FDCAN_CCCR_INIT_Msk);
            if (wait_init(false)) {
                st = DRV_FDCAN_OK;
            } else {
                latch_hw_fault();
                st = DRV_FDCAN_ERR_HW_TIMEOUT;
            }
        }
    } else {
        /* NULL timing: DRV_FDCAN_ERR_PARAM. */
    }
    return st;
}

void drv_fdcan_set_tx_allowed(bool allowed)
{
#if defined(CAN_INV_HOST_TEST)
    /* Count the caller's request, before the in-driver latch can refuse it,
     * so a host test can see the core re-arm TX even when the driver barrier holds. */
    if (allowed) {
        s_host_tx_allow_true_calls++;
    }
#endif
    /* In-driver barrier: TX cannot be re-armed while the INIT timeout fault is latched. */
    s_tx_allowed = allowed && (!s_drv_hw_fault);
}

bool drv_fdcan_hw_faulted(void)
{
    return s_drv_hw_fault;
}

#if defined(CAN_INV_HOST_TEST)
/* Host unit-test hook only: models a reset, which is the only thing that clears the
 * latched INIT timeout fault. Not compiled on target. */
void drv_fdcan_test_reset_hw_fault(void)
{
    s_drv_hw_fault = false;
}

void drv_fdcan_test_reset_tx_observe(void)
{
    s_host_tx_allow_true_calls = 0u;
    s_host_send_calls = 0u;
}

uint32_t drv_fdcan_test_tx_allow_true_calls(void)
{
    return s_host_tx_allow_true_calls;
}

uint32_t drv_fdcan_test_send_calls(void)
{
    return s_host_send_calls;
}
#endif

bool drv_fdcan_monitoring_mode(void)
{
    return (rd(FDCAN_HW_FDCAN1_BASE, REG_CCCR) & DRV_FDCAN_CCCR_MON_Msk) != 0u;
}

bool drv_fdcan_bus_off(void)
{
    return (rd(FDCAN_HW_FDCAN1_BASE, REG_PSR) & PSR_BO_Msk) != 0u;
}

bool drv_fdcan_init_mode(void)
{
    return (rd(FDCAN_HW_FDCAN1_BASE, REG_CCCR) & DRV_FDCAN_CCCR_INIT_Msk) != 0u;
}

void drv_fdcan_start_bus_off_recovery(void)
{
    if ((!s_drv_hw_fault) && drv_fdcan_init_mode()) {
        wr(FDCAN_HW_FDCAN1_BASE, REG_CCCR,
           rd(FDCAN_HW_FDCAN1_BASE, REG_CCCR) & ~DRV_FDCAN_CCCR_INIT_Msk);
    }
}

uint8_t drv_fdcan_tec(void)
{
    return (uint8_t)(rd(FDCAN_HW_FDCAN1_BASE, REG_ECR) & 0xFFu);
}

uint8_t drv_fdcan_rec(void)
{
    return (uint8_t)((rd(FDCAN_HW_FDCAN1_BASE, REG_ECR) >> 8) & 0x7Fu);
}

drv_fdcan_status_t drv_fdcan_send(const can_inv_frame_t *frame)
{
    drv_fdcan_status_t st;

#if defined(CAN_INV_HOST_TEST)
    /* Count every submit, including those the driver later blocks. */
    s_host_send_calls++;
#endif

    if (frame == NULL) {
        st = DRV_FDCAN_ERR_PARAM;
    } else if (s_drv_hw_fault || (!s_tx_allowed) || drv_fdcan_monitoring_mode() || drv_fdcan_bus_off() ||
               drv_fdcan_init_mode() || (!can_inv_codec_tx_allowed(frame))) {
        st = DRV_FDCAN_ERR_TX_BLOCKED;
    } else {
        uint32_t fqs = rd(FDCAN_HW_FDCAN1_BASE, REG_TXFQS);
        if ((fqs & TXFQS_TFQF_Msk) != 0u) {
            st = DRV_FDCAN_ERR_FIFO_FULL;
        } else {
            uint32_t idx = (fqs >> TXFQS_TFQPI_Pos) & TXFQS_TFQPI_Msk;
            uint32_t base = FDCAN_HW_MSG_RAM_BASE +
                            ((MRAM_TX_START_W + (idx * MRAM_ELEM_WORDS)) * 4u);
            uint32_t t0 = (frame->id & 0x7FFu) << 18; /* standard ID, XTD = 0, RTR = 0 */
            uint32_t t1 = ((uint32_t)frame->dlc & 0xFu) << 16; /* FDF = 0, BRS = 0 */
            uint32_t d0 = (uint32_t)frame->data[0] | ((uint32_t)frame->data[1] << 8) |
                          ((uint32_t)frame->data[2] << 16) | ((uint32_t)frame->data[3] << 24);
            uint32_t d1 = (uint32_t)frame->data[4] | ((uint32_t)frame->data[5] << 8) |
                          ((uint32_t)frame->data[6] << 16) | ((uint32_t)frame->data[7] << 24);
            fdcan_hw_write32(base, t0);
            fdcan_hw_write32(base + 4u, t1);
            fdcan_hw_write32(base + 8u, d0);
            fdcan_hw_write32(base + 12u, d1);
            wr(FDCAN_HW_FDCAN1_BASE, REG_TXBAR, 1uL << idx);
            s_tx_count++;
            s_tx_id_count[frame->id & 0x7FFu]++;
            st = DRV_FDCAN_OK;
        }
    }
    return st;
}

uint32_t drv_fdcan_tx_count(void)
{
    return s_tx_count;
}

uint32_t drv_fdcan_tx_id_count(uint32_t id)
{
    uint32_t n = 0u;

    if (id < TX_ID_SLOTS) {
        n = s_tx_id_count[id];
    }
    return n;
}

bool drv_fdcan_rx_pop(can_inv_frame_t *out)
{
    bool got = false;
    uint32_t s = rd(FDCAN_HW_FDCAN1_BASE, REG_RXF0S);

    if ((out != NULL) && ((s & RXF0S_F0FL_Msk) != 0u)) {
        uint32_t gi = (s >> RXF0S_F0GI_Pos) & 0x3Fu;
        uint32_t base = FDCAN_HW_MSG_RAM_BASE + (gi * MRAM_ELEM_WORDS * 4u);
        uint32_t r0 = fdcan_hw_read32(base);
        uint32_t r1 = fdcan_hw_read32(base + 4u);
        uint32_t d0 = fdcan_hw_read32(base + 8u);
        uint32_t d1 = fdcan_hw_read32(base + 12u);
        uint32_t i;

        for (i = 0u; i < (uint32_t)(sizeof(out->data) / sizeof(out->data[0])); i++) {
            out->data[i] = 0u;
        }
        out->extended = (r0 & (1uL << 30)) != 0u;
        out->remote = (r0 & (1uL << 29)) != 0u;
        out->fd = (r1 & (1uL << 21)) != 0u;
        out->id = out->extended ? (r0 & 0x1FFFFFFFu) : ((r0 >> 18) & 0x7FFu);
        out->dlc = (uint8_t)((r1 >> 16) & 0xFu);
        out->data[0] = (uint8_t)(d0 & 0xFFu);
        out->data[1] = (uint8_t)((d0 >> 8) & 0xFFu);
        out->data[2] = (uint8_t)((d0 >> 16) & 0xFFu);
        out->data[3] = (uint8_t)((d0 >> 24) & 0xFFu);
        out->data[4] = (uint8_t)(d1 & 0xFFu);
        out->data[5] = (uint8_t)((d1 >> 8) & 0xFFu);
        out->data[6] = (uint8_t)((d1 >> 16) & 0xFFu);
        out->data[7] = (uint8_t)((d1 >> 24) & 0xFFu);
        wr(FDCAN_HW_FDCAN1_BASE, REG_RXF0A, gi);
        got = true;
    }
    return got;
}

void drv_fdcan_rx_isr_clear(void)
{
    /* Clear RF0N by writing 1 (RM0468 Rev 3 section 61.5.15 p.2578: a flag is cleared
     * by writing a 1 to the corresponding bit position; writing a 0 has no effect). */
    wr(FDCAN_HW_FDCAN1_BASE, REG_IR, IR_RF0N_Msk);
}

void drv_fdcan_err_isr(void)
{
    wr(FDCAN_HW_FDCAN1_BASE, REG_IR, IR_BO_Msk);
}

/* Register constants checked so the cited values cannot drift. */
_Static_assert(DRV_FDCAN1_BASE_ADDR == 0x4000A000u, "FDCAN1 base");
_Static_assert(DRV_FDCAN_CCU_BASE_ADDR == 0x4000A800u, "CAN CCU base");
_Static_assert(DRV_FDCAN_MSG_RAM_BASE_ADDR == 0x4000AC00u, "Message RAM base");
_Static_assert((DRV_FDCAN_CCCR_INIT_Msk | DRV_FDCAN_CCCR_CCE_Msk | DRV_FDCAN_CCCR_ASM_Msk |
                DRV_FDCAN_CCCR_MON_Msk | DRV_FDCAN_CCCR_FDOE_Msk) == 0x127u, "CCCR bit masks");
