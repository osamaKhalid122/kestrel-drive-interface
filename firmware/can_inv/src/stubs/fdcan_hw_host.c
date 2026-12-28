/*
 * KDI-1 WP4 CAN: host model of the FDCAN1 hardware behind fdcan_hw.h. Host tests only.
 *
 * Models the behaviour the driver relies on, from RM0468 Rev 3:
 *   - CCCR (61.5.6): INIT reads back as written; CCE cleared when INIT cleared; reset 0x1.
 *   - RXF0S/RXF0A (61.5.27/28): fill level, get index, acknowledge advances the FIFO.
 *   - TXFQS/TXBAR (61.5.35, 61.5.38): put index, free level, add request transmits.
 *   - PSR.BO (61.5.13) and ECR (61.5.12) set by the test.
 *   - IR (61.5.15 p.2578): a flag is cleared by writing a 1; writing a 0 has no effect.
 * Message RAM layout follows 61.4.18/61.4.19 (classic element = 4 words).
 */
#include "fdcan_hw.h"

#include <string.h>

#include "fdcan_hw_host.h"
#if defined(CAN_INV_HOST_TEST) && defined(BUILD_PROFILE_RELEASE)
#error "CAN_INV_HOST_TEST hooks must not be compiled in a RELEASE build"
#endif

#define HOST_REG_WORDS   (0x100u / 4u)
#define HOST_MRAM_WORDS  (256u)
#define HOST_ELEM_WORDS  (4u)
#define HOST_RX_ELEMS    (16u)
#define HOST_TX_ELEMS    (4u)

static void (*s_rx_ack_hook)(void) = NULL;
static uint32_t s_rx_ack_hook_at = 0u;
static uint32_t s_rx_ack_count = 0u;

static uint32_t s_fdcan[HOST_REG_WORDS];
static uint32_t s_ccu[4];
static uint32_t s_mram[HOST_MRAM_WORDS];
static uint32_t s_rcc;
static uint32_t s_nvic;
static uint32_t s_init_stuck;     /* polls before INIT follows the written value */
static bool     s_init_never;
static uint32_t s_init_pending;   /* INIT value written while stuck; applied when the countdown ends */
static bool     s_init_pending_valid;
static uint32_t s_cccr_reads;     /* CCCR reads since fdcan_host_reset() */
static can_inv_frame_t s_tx_log[FDCAN_HOST_TX_LOG];
static uint32_t s_tx_log_count;
static uint32_t s_tx_id_01a;
static uint32_t s_rcc_writes;
static uint32_t s_nvic_writes;
static uint32_t s_ccu_writes;

static uint32_t rx_get_index(void)
{
    return (s_fdcan[0xA4u / 4u] >> 8) & 0x3Fu;
}

static uint32_t rx_fill(void)
{
    return s_fdcan[0xA4u / 4u] & 0x7Fu;
}

static void rx_set(uint32_t fill, uint32_t get)
{
    uint32_t put = (get + fill) % HOST_RX_ELEMS;
    uint32_t v = s_fdcan[0xA4u / 4u] & ~(((uint32_t)0x3Fu << 16) | ((uint32_t)0x3Fu << 8) | 0x7Fu);

    s_fdcan[0xA4u / 4u] = v | ((uint32_t)put << 16) | ((uint32_t)get << 8) | fill;
}

static void tx_record(uint32_t idx)
{
    const uint32_t base = (HOST_RX_ELEMS * HOST_ELEM_WORDS) + (idx * HOST_ELEM_WORDS);
    const uint32_t t0 = s_mram[base];
    const uint32_t t1 = s_mram[base + 1u];
    const uint32_t d0 = s_mram[base + 2u];
    const uint32_t d1 = s_mram[base + 3u];

    if (s_tx_log_count < FDCAN_HOST_TX_LOG) {
        can_inv_frame_t *f = &s_tx_log[s_tx_log_count];
        (void)memset(f, 0, sizeof(*f));
        f->extended = ((t0 >> 30) & 1u) != 0u;
        f->remote = ((t0 >> 29) & 1u) != 0u;
        f->fd = ((t1 >> 21) & 1u) != 0u;
        f->id = f->extended ? (t0 & 0x1FFFFFFFu) : ((t0 >> 18) & 0x7FFu);
        f->dlc = (uint8_t)((t1 >> 16) & 0xFu);
        f->data[0] = (uint8_t)(d0 & 0xFFu);
        f->data[1] = (uint8_t)((d0 >> 8) & 0xFFu);
        f->data[2] = (uint8_t)((d0 >> 16) & 0xFFu);
        f->data[3] = (uint8_t)((d0 >> 24) & 0xFFu);
        f->data[4] = (uint8_t)(d1 & 0xFFu);
        f->data[5] = (uint8_t)((d1 >> 8) & 0xFFu);
        f->data[6] = (uint8_t)((d1 >> 16) & 0xFFu);
        f->data[7] = (uint8_t)((d1 >> 24) & 0xFFu);
        s_tx_log_count++;
        if (f->id == 0x01Au) {
            s_tx_id_01a++;
        }
    }
}

static void fdcan_write(uint32_t off, uint32_t value)
{
    switch (off) {
    case 0x18u: {
        uint32_t cur = s_fdcan[off / 4u];
        uint32_t next = value;
        if (s_init_never || (s_init_stuck != 0u)) {
            /* Freeze INIT now; remember the requested value so INIT follows it
             * once the stuck countdown ends (comment on s_init_stuck). */
            s_init_pending = next & 1u;
            s_init_pending_valid = !s_init_never;
            next = (next & ~1u) | (cur & 1u);
        }
        if ((next & 1u) == 0u) {
            next &= ~0x2u; /* CCE cleared when INIT cleared (61.4.1) */
        }
        s_fdcan[off / 4u] = next;
        break;
    }
    case 0x50u:
        s_fdcan[off / 4u] &= ~value; /* write 1 to clear (61.5.15 p.2578) */
        break;
    case 0xA8u: {
        uint32_t fill = rx_fill();
        if (fill != 0u) {
            rx_set(fill - 1u, (rx_get_index() + 1u) % HOST_RX_ELEMS);
            s_rx_ack_count++;
            if ((s_rx_ack_hook != NULL) && (s_rx_ack_count == s_rx_ack_hook_at)) {
                s_rx_ack_hook();
            }
        }
        break;
    }
    case 0xD0u: {
        uint32_t i;
        for (i = 0u; i < 32u; i++) {
            if ((value & ((uint32_t)1u << i)) != 0u) {
                tx_record(i);
            }
        }
        break;
    }
    case 0xA4u:
    case 0xC4u:
    case 0x40u:
    case 0x44u:
        break; /* read-only status */
    default:
        if (off < 0x100u) {
            s_fdcan[off / 4u] = value;
        }
        break;
    }
}

uint32_t fdcan_hw_read32(uint32_t addr)
{
    uint32_t v = 0u;

    if ((addr >= FDCAN_HW_FDCAN1_BASE) && (addr < (FDCAN_HW_FDCAN1_BASE + 0x100u))) {
        uint32_t off = addr - FDCAN_HW_FDCAN1_BASE;
        if (off == 0x18u) {
            s_cccr_reads++;
            if (s_init_stuck != 0u) {
                s_init_stuck--;
                if ((s_init_stuck == 0u) && s_init_pending_valid) {
                    s_fdcan[off / 4u] = (s_fdcan[off / 4u] & ~1u) | s_init_pending;
                    if (s_init_pending == 0u) {
                        s_fdcan[off / 4u] &= ~0x2u; /* CCE cleared when INIT cleared (61.4.1) */
                    }
                    s_init_pending_valid = false;
                }
            }
        }
        v = s_fdcan[off / 4u];
    } else if ((addr >= FDCAN_HW_CCU_BASE) && (addr < (FDCAN_HW_CCU_BASE + 0x10u))) {
        v = s_ccu[(addr - FDCAN_HW_CCU_BASE) / 4u];
    } else if ((addr >= FDCAN_HW_MSG_RAM_BASE) &&
               (addr < (FDCAN_HW_MSG_RAM_BASE + (HOST_MRAM_WORDS * 4u)))) {
        v = s_mram[(addr - FDCAN_HW_MSG_RAM_BASE) / 4u];
    } else if (addr == FDCAN_HW_RCC_APB1HENR) {
        v = s_rcc;
    } else if (addr == FDCAN_HW_NVIC_ISER0) {
        v = s_nvic;
    } else {
        v = 0u;
    }
    return v;
}

void fdcan_hw_write32(uint32_t addr, uint32_t value)
{
    if ((addr >= FDCAN_HW_FDCAN1_BASE) && (addr < (FDCAN_HW_FDCAN1_BASE + 0x100u))) {
        fdcan_write(addr - FDCAN_HW_FDCAN1_BASE, value);
    } else if ((addr >= FDCAN_HW_CCU_BASE) && (addr < (FDCAN_HW_CCU_BASE + 0x10u))) {
        s_ccu[(addr - FDCAN_HW_CCU_BASE) / 4u] = value;
        s_ccu_writes++;
    } else if ((addr >= FDCAN_HW_MSG_RAM_BASE) &&
               (addr < (FDCAN_HW_MSG_RAM_BASE + (HOST_MRAM_WORDS * 4u)))) {
        s_mram[(addr - FDCAN_HW_MSG_RAM_BASE) / 4u] = value;
    } else if (addr == FDCAN_HW_RCC_APB1HENR) {
        s_rcc = value;
        s_rcc_writes++;
    } else if (addr == FDCAN_HW_NVIC_ISER0) {
        s_nvic |= value;
        s_nvic_writes++;
    } else {
        /* outside the modelled map: ignored */
    }
}

void fdcan_host_reset(void)
{
    s_rx_ack_hook = NULL;
    s_rx_ack_hook_at = 0u;
    s_rx_ack_count = 0u;
    (void)memset(s_fdcan, 0, sizeof(s_fdcan));
    (void)memset(s_ccu, 0, sizeof(s_ccu));
    (void)memset(s_mram, 0, sizeof(s_mram));
    (void)memset(s_tx_log, 0, sizeof(s_tx_log));
    s_fdcan[0x18u / 4u] = 0x1u;  /* CCCR reset 0x0000 0001 (61.5.6) */
    s_ccu[1] = 0x4u;     /* CCU_CCFG reset 0x0000 0004 (61.7.2) */
    s_rcc = 0u;
    s_nvic = 0u;
    s_init_stuck = 0u;
    s_init_never = false;
    s_init_pending = 0u;
    s_init_pending_valid = false;
    s_cccr_reads = 0u;
    s_tx_log_count = 0u;
    s_tx_id_01a = 0u;
    s_rcc_writes = 0u;
    s_nvic_writes = 0u;
    s_ccu_writes = 0u;
    s_fdcan[0xC4u / 4u] = HOST_TX_ELEMS; /* TFFL = free level */
}

uint32_t fdcan_host_reg(uint32_t addr)
{
    return fdcan_hw_read32(addr);
}

void fdcan_host_set_bus_off(bool bus_off)
{
    if (bus_off) {
        s_fdcan[0x44u / 4u] |= 0x80u;
        s_fdcan[0x18u / 4u] |= 0x1u; /* Bus_Off sets INIT (61.4.1) */
    } else {
        s_fdcan[0x44u / 4u] &= ~0x80u;
    }
}

void fdcan_host_set_error_counts(uint8_t tec, uint8_t rec)
{
    s_fdcan[0x40u / 4u] = (uint32_t)tec | ((uint32_t)rec << 8);
}

void fdcan_host_rx_push(const can_inv_frame_t *f)
{
    uint32_t fill = rx_fill();

    if ((f != NULL) && (fill < HOST_RX_ELEMS)) {
        uint32_t put = (rx_get_index() + fill) % HOST_RX_ELEMS;
        uint32_t base = put * HOST_ELEM_WORDS;
        uint32_t r0 = f->extended ? (f->id & 0x1FFFFFFFu) : ((uint32_t)(f->id & 0x7FFu) << 18);
        if (f->extended) {
            r0 |= (uint32_t)1u << 30;
        }
        if (f->remote) {
            r0 |= (uint32_t)1u << 29;
        }
        s_mram[base] = r0;
        s_mram[base + 1u] = ((uint32_t)f->dlc << 16) | (f->fd ? ((uint32_t)1u << 21) : 0u);
        s_mram[base + 2u] = (uint32_t)f->data[0] | ((uint32_t)f->data[1] << 8) |
                            ((uint32_t)f->data[2] << 16) | ((uint32_t)f->data[3] << 24);
        s_mram[base + 3u] = (uint32_t)f->data[4] | ((uint32_t)f->data[5] << 8) |
                            ((uint32_t)f->data[6] << 16) | ((uint32_t)f->data[7] << 24);
        rx_set(fill + 1u, rx_get_index());
        s_fdcan[0x50u / 4u] |= 1u; /* RF0N */
    }
}

uint32_t fdcan_host_tx_log_count(void)
{
    return s_tx_log_count;
}

bool fdcan_host_tx_log_get(uint32_t index, can_inv_frame_t *out)
{
    bool ok = false;

    if ((out != NULL) && (index < s_tx_log_count)) {
        *out = s_tx_log[index];
        ok = true;
    }
    return ok;
}

uint32_t fdcan_host_tx_log_id_count(uint32_t id)
{
    uint32_t n = 0u;
    uint32_t i;

    const uint32_t cap = (uint32_t)(sizeof(s_tx_log) / sizeof(s_tx_log[0]));

    for (i = 0u; i < cap; i++) {
        if ((i < s_tx_log_count) && (s_tx_log[i].id == id)) {
            n++;
        }
    }
    return n;
}

void fdcan_host_tx_set_full(bool full)
{
    if (full) {
        s_fdcan[0xC4u / 4u] |= (uint32_t)1u << 21; /* TFQF */
    } else {
        s_fdcan[0xC4u / 4u] &= ~((uint32_t)1u << 21);
    }
}

void fdcan_host_init_stuck(uint32_t polls, bool never)
{
    s_init_stuck = polls;
    s_init_never = never;
}

void fdcan_host_set_rx_fill_raw(uint32_t fill)
{
    rx_set(fill, rx_get_index());
}

void fdcan_host_set_init_bit(bool init)
{
    if (init) {
        s_fdcan[0x18u / 4u] |= 0x1u;
    } else {
        s_fdcan[0x18u / 4u] &= ~0x1u;
    }
}

uint32_t fdcan_host_rcc_write_count(void)
{
    return s_rcc_writes;
}

uint32_t fdcan_host_nvic_write_count(void)
{
    return s_nvic_writes;
}

uint32_t fdcan_host_ccu_write_count(void)
{
    return s_ccu_writes;
}

uint32_t fdcan_host_cccr_read_count(void)
{
    return s_cccr_reads;
}

void fdcan_host_set_rx_ack_hook(void (*hook)(void), uint32_t after_acks)
{
    s_rx_ack_hook = hook;
    s_rx_ack_hook_at = after_acks;
    s_rx_ack_count = 0u;
}

uint32_t fdcan_host_rx_fill(void)
{
    return rx_fill();
}
