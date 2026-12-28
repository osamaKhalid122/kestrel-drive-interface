/**
 * @file service_port.c
 * @brief WP6 implementation of contract service_port_if.h (contracts v1.2).
 *
 * Bounded line framer (CR, LF, CRLF each end one line; Lead ruling 3),
 * tokenizer, table dispatch, D7 unlock (SHA-256, per channel, rate limited;
 * Lead rulings 1 and 2) and D6 session timeout (Lead ruling 4).
 */

/* Lead macro standard: host-test code must never be compiled into a RELEASE build. */
#if defined(KDI1_TEST_HOOKS) && defined(BUILD_PROFILE_RELEASE)
#error "KDI1_TEST_HOOKS must not be defined in a BUILD_PROFILE_RELEASE build"
#endif
#if defined(SERVICE_TEST_HOOKS) && defined(BUILD_PROFILE_RELEASE)
#error "SERVICE_TEST_HOOKS must not be defined in a BUILD_PROFILE_RELEASE build"
#endif
#if defined(SERVICE_HOST_BOUNDED_LOOP) && defined(BUILD_PROFILE_RELEASE)
#error "SERVICE_HOST_BOUNDED_LOOP must not be defined in a BUILD_PROFILE_RELEASE build"
#endif

#include "service_hooks_cfg.h"
#include "service_port_if.h"

#include <stdatomic.h>
#include <stddef.h>
#include <stdint.h>

#include "drv_uart.h"
#include "drv_usb_cdc.h"
#include "safety_ctrl.h"
#include "service_internal.h"
#include "service_sha256.h"
#include "supervision_if.h"

/** @brief Per-channel line assembly state. */
typedef struct {
    char     buf[SERVICE_PORT_MAX_LINE_BYTES];
    uint32_t len;
    bool     overflow;
    bool     bad_char;
    bool     prev_was_cr;
} sp_framer_t;

static service_cmd_desc_t       s_cmds[SERVICE_PORT_MAX_CMDS];
static uint32_t                 s_cmd_count;
static service_session_status_t s_session;
static bool                     s_initialized;

/* WP6-03: seqlock guarding the published session snapshot (single writer: service task). */
static _Atomic uint32_t         s_seq;
static service_session_status_t s_published;
#if defined(KDI1_TEST_HOOKS)
static bool s_test_tear_seq;
static uint32_t s_test_tear_count;   /* tear this many reads, then let the read succeed */
static uint32_t s_test_seq_attempts; /* seqlock read attempts since last reset */
#endif

static void sp_publish(void);

static sp_framer_t              s_framers[SERVICE_CHANNEL_COUNT];
static uint32_t                 s_now_ms;
static bool                     s_line_accepted;

static bool                     s_holder_valid;
static service_channel_t        s_holder;
static uint32_t                 s_holder_expires_ms;

static uint32_t                 s_fail_run[SERVICE_CHANNEL_COUNT];
static bool                     s_lockout[SERVICE_CHANNEL_COUNT];
static uint32_t                 s_lockout_until_ms[SERVICE_CHANNEL_COUNT];

static bsp_flash_cfg_block_t    s_cfg;
static bool                     s_cfg_valid;

static bool                     s_session_active;
static service_channel_t        s_session_ch;
static bool                     s_usb_was_connected;
static service_reboot_fn_t      s_reboot_hook;

static bool sp_name_equal(const char *a, const char *b)
{
    bool equal = true;
    bool done = false;
    uint32_t i;

    for (i = 0u; (i < SERVICE_PORT_MAX_LINE_BYTES) && (!done); i++) {
        if (a[i] != b[i]) {
            equal = false;
            done = true;
        } else if (a[i] == '\0') {
            done = true;
        } else {
            /* continue */
        }
    }
    if (!done) {
        equal = false;
    }
    return equal;
}

static bool sp_channel_valid(service_channel_t ch)
{
    return (ch == SERVICE_CH_USB_CDC) || (ch == SERVICE_CH_UART3);
}

/* IEEE 802.3 CRC-32, reflected polynomial 0xEDB88320, init/xorout 0xFFFFFFFF
 * (WP1 bsp_config_block.h, WP1-07). */
static uint32_t sp_crc32(const uint8_t *data, uint32_t len)
{
    uint32_t crc = 0xFFFFFFFFu;
    uint32_t i;
    uint32_t b;

    for (i = 0u; i < len; i++) {
        crc ^= (uint32_t)data[i];
        for (b = 0u; b < 8u; b++) {
            if ((crc & 1u) != 0u) {
                crc = (crc >> 1) ^ 0xEDB88320u;
            } else {
                crc = crc >> 1;
            }
        }
    }
    return crc ^ 0xFFFFFFFFu;
}

static void sp_zero(char *buf, uint32_t len)
{
    volatile char *p = buf;
    uint32_t i;

    for (i = 0u; i < len; i++) {
        p[i] = '\0';
    }
}

static void sp_clear_unlock(void)
{
    if (s_holder_valid) {
        s_holder_valid = false;
        s_session.unlocked = false;
        (void)safety_ctrl_set_unlock(false, SAFETY_SRC_SERVICE_PORT);
    }
}

static bool sp_holder_expired(uint32_t now_ms)
{
    /* Wrap-safe: expired once now has reached the expiry tick. */
    return (now_ms - s_holder_expires_ms) < 0x80000000u;
}

static void sp_refresh_unlock_view(void)
{
    s_session.unlocked = s_holder_valid;
    if (s_holder_valid) {
        s_session.active_channel = s_holder;
        s_session.unlock_expires_ms = s_holder_expires_ms;
    }
}

static void sp_log_unlock_fail(service_channel_t ch, const char *reason)
{
    /* CD-10: fixed text only; never token bytes. */
    if (ch == SERVICE_CH_USB_CDC) {
        if (reason[0] == 'l') {
            (void)supervision_log_write(SUPERVISION_LOG_WARN, s_now_ms, "unlock refused: lockout usb");
        } else {
            (void)supervision_log_write(SUPERVISION_LOG_WARN, s_now_ms, "unlock failed: usb");
        }
    } else {
        if (reason[0] == 'l') {
            (void)supervision_log_write(SUPERVISION_LOG_WARN, s_now_ms, "unlock refused: lockout uart");
        } else {
            (void)supervision_log_write(SUPERVISION_LOG_WARN, s_now_ms, "unlock failed: uart");
        }
    }
}

static bool sp_hash_erased(const uint8_t hash[32])
{
    uint32_t i;
    bool erased = true;

    for (i = 0u; i < 32u; i++) {
        if (hash[i] != 0xFFu) {
            erased = false;
        }
    }
    return erased;
}

/* Lead ruling: an all-0x00 hash is also an erased credential. */
static bool sp_hash_blank(const uint8_t hash[32])
{
    uint32_t i;
    bool blank = true;

    for (i = 0u; i < 32u; i++) {
        if (hash[i] != 0x00u) {
            blank = false;
        }
    }
    return blank;
}

static void sp_note_failure(service_channel_t ch)
{
    uint32_t idx = (uint32_t)ch;

    /* WP6-02: saturate, never wrap. */
    if (s_session.auth_fail_count < 0xFFFFFFFFu) {
        s_session.auth_fail_count++;
    }
    sp_log_unlock_fail(ch, "f");
    /* Lockout starts at the limit and blocks further attempts, so the count
     * never exceeds SERVICE_UNLOCK_FAIL_LIMIT. */
    s_fail_run[idx]++;
    if (s_fail_run[idx] >= SERVICE_UNLOCK_FAIL_LIMIT) {
        s_lockout[idx] = true;
        s_lockout_until_ms[idx] = s_now_ms + SERVICE_UNLOCK_LOCKOUT_MS;
    }
}

static void sp_update_lockouts(uint32_t now_ms)
{
    uint32_t i;
    const uint32_t lockout_count = (uint32_t)(sizeof(s_lockout) / sizeof(s_lockout[0]));

    _Static_assert((sizeof(s_lockout) / sizeof(s_lockout[0])) == SERVICE_CHANNEL_COUNT,
                   "lockout array has SERVICE_CHANNEL_COUNT entries");
    for (i = 0u; i < lockout_count; i++) {
        if (s_lockout[i] && ((now_ms - s_lockout_until_ms[i]) < 0x80000000u)) {
            s_lockout[i] = false;
            s_fail_run[i] = 0u;
        }
    }
}

/* ---------------- output ---------------- */

static void sp_channel_write(service_channel_t ch, const char *text, uint32_t len)
{
    uint32_t sent = 0u;

    while (sent < len) {
        uint32_t n = 0u;
        if (ch == SERVICE_CH_USB_CDC) {
            (void)drv_usb_cdc_write((const uint8_t *)&text[sent], len - sent, &n);
        } else {
            (void)drv_uart_write((const uint8_t *)&text[sent], len - sent, &n);
        }
        /* A driver error leaves n == 0, so one check covers both. */
        if (n == 0u) {
            break; /* driver full or not initialised: drop the remainder (bounded) */
        }
        sent += n;
    }
}

static uint32_t sp_strlen_bounded(const char *s)
{
    uint32_t n = 0u;

    while (s[n] != '\0') { /* replies are short literals, far below max */
        n++;
    }
    return n;
}

void service_reply(service_channel_t ch, service_write_fn_t write, const char *text)
{
    static const char crlf[2] = { '\r', '\n' };

    if (text != NULL) {
        uint32_t n = sp_strlen_bounded(text);

        if (write != NULL) {
            write(ch, text, n);
            write(ch, crlf, 2u);
        }
    }
}

/* ---------------- dispatch ---------------- */

static uint32_t sp_tokenize(char *line, const char *argv[SERVICE_PORT_MAX_ARGS], bool *too_many)
{
    uint32_t argc = 0u;
    uint32_t i = 0u;

    *too_many = false;
    while (line[i] != '\0') {
        if ((line[i] == ' ') || (line[i] == '\t')) {
            line[i] = '\0';
            i++;
        } else {
            if (argc < SERVICE_PORT_MAX_ARGS) {
                argv[argc] = &line[i];
                argc++;
            } else {
                *too_many = true;
            }
            while ((line[i] != '\0') && (line[i] != ' ') && (line[i] != '\t')) {
                i++;
            }
        }
    }
    return argc;
}

static void sp_dispatch_line(service_channel_t ch, sp_framer_t *fr)
{
    const char *argv[SERVICE_PORT_MAX_ARGS];
    bool too_many = false;
    const service_cmd_desc_t *found = NULL;

    s_session.rx_lines_count++;
    s_line_accepted = false;

    if (fr->overflow) {
        service_reply(ch, sp_channel_write, "err: line too long");
    } else if (fr->bad_char) {
        service_reply(ch, sp_channel_write, "err: invalid character");
    } else {
        fr->buf[fr->len] = '\0';
        uint32_t argc = sp_tokenize(fr->buf, argv, &too_many);

        if (too_many) {
            service_reply(ch, sp_channel_write, "err: too many arguments");
        } else if (argc > 0u) {
            uint32_t i;

            for (i = 0u; (i < s_cmd_count) && (found == NULL); i++) {
                if (sp_name_equal(s_cmds[i].name, argv[0])) {
                    found = &s_cmds[i];
                }
            }
            if (found == NULL) {
                service_reply(ch, sp_channel_write, "err: unknown command");
            } else {
                service_port_status_t st = found->handler(ch, argc, argv, sp_channel_write);

                if ((st == SERVICE_PORT_OK) && s_line_accepted &&
                    s_session_active && (ch == s_session_ch)) {
                    s_session.last_rx_ms = s_now_ms;
                }
            }
        } else {
            /* Empty line: ignored, not a command. */
        }
    }
    /* Token bytes (unlock credential) never linger in the line buffer. */
    sp_zero(fr->buf, SERVICE_PORT_MAX_LINE_BYTES);
    fr->len = 0u;
    fr->overflow = false;
    fr->bad_char = false;
}

static void sp_feed_byte(service_channel_t ch, sp_framer_t *fr, uint8_t byte)
{
    bool terminator = false;

    if (byte == (uint8_t)'\r') {
        terminator = true;
        fr->prev_was_cr = true;
    } else if (byte == (uint8_t)'\n') {
        if (fr->prev_was_cr) {
            fr->prev_was_cr = false; /* LF of a CRLF pair: already terminated */
        } else {
            terminator = true;
        }
    } else {
        fr->prev_was_cr = false;
        if ((byte == (uint8_t)' ') || (byte == (uint8_t)'\t') ||
            ((byte >= 0x21u) && (byte <= 0x7Eu))) {
            if (fr->len < (SERVICE_PORT_MAX_LINE_BYTES - 1u)) {
                fr->buf[fr->len] = (char)byte;
                fr->len++;
            } else {
                fr->overflow = true;
            }
        } else {
            fr->bad_char = true;
        }
    }

    if (terminator) {
        sp_dispatch_line(ch, fr);
    }
}

static void sp_poll_channel(service_channel_t ch)
{
    uint8_t chunk[SERVICE_POLL_RX_BUDGET_BYTES];
    uint32_t n = 0u;
    bool ok;

    if (ch == SERVICE_CH_USB_CDC) {
        ok = (drv_usb_cdc_read(chunk, SERVICE_POLL_RX_BUDGET_BYTES, &n) == DRV_USB_CDC_OK);
    } else {
        ok = (drv_uart_read(chunk, SERVICE_POLL_RX_BUDGET_BYTES, &n) == DRV_UART_OK);
    }
    if (ok) {
        uint32_t i;

        for (i = 0u; i < n; i++) { /* n <= SERVICE_POLL_RX_BUDGET_BYTES */
            sp_feed_byte(ch, &s_framers[(uint32_t)ch], chunk[i]);
        }
    }
}

static bool sp_lv_enabled(void)
{
    safety_state_t st = safety_ctrl_get_state();

    return (st == SAFETY_STATE_LV_ENABLING) || (st == SAFETY_STATE_LV_ON);
}

static void sp_check_timers(uint32_t now_ms)
{
    bool usb_connected = drv_usb_cdc_is_connected();

    s_session.usb_connected = usb_connected;
    if (s_usb_was_connected && (!usb_connected)) {
        /* Lead ruling 2: disconnect clears the unlock. */
        sp_clear_unlock();
    }
    s_usb_was_connected = usb_connected;

    if (s_holder_valid && sp_holder_expired(now_ms)) {
        sp_clear_unlock();
    }

    if (s_session_active && sp_lv_enabled() &&
        ((now_ms - s_session.last_rx_ms) >= s_session.session_timeout_ms)) {
        (void)safety_ctrl_request(SAFETY_REQ_DISABLE, SAFETY_SRC_SERVICE_PORT);
        s_session.session_timed_out = true;
        s_session_active = false;
        sp_clear_unlock();
    }
    if (s_session_active && (!sp_lv_enabled()) &&
        ((now_ms - s_session.last_rx_ms) >= s_session.session_timeout_ms)) {
        /* LV already off: session ends without a disable request. */
        s_session_active = false;
    }
    sp_refresh_unlock_view();
}

/* ---------------- contract API ---------------- */

service_port_status_t service_port_init(uint32_t session_timeout_ms)
{
    service_port_status_t st = SERVICE_PORT_OK;

    if (session_timeout_ms == 0u) {
        st = SERVICE_PORT_ERR_PARAM;
    } else {
        uint32_t i;
        uint32_t c;

        const uint32_t cmd_slots = (uint32_t)(sizeof(s_cmds) / sizeof(s_cmds[0]));

        _Static_assert((sizeof(s_cmds) / sizeof(s_cmds[0])) == SERVICE_PORT_MAX_CMDS,
                       "command table has SERVICE_PORT_MAX_CMDS entries");
        for (i = 0u; i < cmd_slots; i++) {
            s_cmds[i].name = NULL;
            s_cmds[i].help = NULL;
            s_cmds[i].handler = NULL;
        }
        s_cmd_count = 0u;

        for (c = 0u; c < SERVICE_CHANNEL_COUNT; c++) {
            sp_zero(s_framers[c].buf, SERVICE_PORT_MAX_LINE_BYTES);
            s_framers[c].len = 0u;
            s_framers[c].overflow = false;
            s_framers[c].bad_char = false;
            s_framers[c].prev_was_cr = false;
            s_fail_run[c] = 0u;
            s_lockout[c] = false;
            s_lockout_until_ms[c] = 0u;
        }

        s_session.last_rx_ms = 0u;
        s_session.unlock_expires_ms = 0u;
        s_session.session_timeout_ms = session_timeout_ms;
        s_session.rx_lines_count = 0u;
        s_session.auth_fail_count = 0u;
        s_session.active_channel = SERVICE_CH_USB_CDC;
        s_session.unlocked = false;
        s_session.session_timed_out = false;
        s_session.usb_connected = false;
        s_holder_valid = false;
        s_holder = SERVICE_CH_USB_CDC;
        s_holder_expires_ms = 0u;
        s_session_active = false;
        s_session_ch = SERVICE_CH_USB_CDC;
        s_usb_was_connected = false;
        s_line_accepted = false;
        s_now_ms = 0u;
        s_initialized = true;
        sp_publish();
    }
    return st;
}

service_port_status_t service_port_register_cmd(const service_cmd_desc_t *desc)
{
    service_port_status_t st = SERVICE_PORT_OK;
    uint32_t i;

    if ((!s_initialized) || (desc == NULL) || (desc->name == NULL) ||
        (desc->handler == NULL)) {
        st = SERVICE_PORT_ERR_PARAM;
    } else if (s_cmd_count >= SERVICE_PORT_MAX_CMDS) {
        st = SERVICE_PORT_ERR_TABLE_FULL;
    } else {
        /* WP6-05: name is 1..31 printable non-space ASCII followed by NUL. */
        {
            uint32_t n = 0u;
            bool bad = false;

            while ((n <= SERVICE_CMD_NAME_MAX_LEN) && (desc->name[n] != '\0')) {
                uint8_t c = (uint8_t)desc->name[n];
                if ((c <= 0x20u) || (c > 0x7Eu)) {
                    bad = true;
                }
                n++;
            }
            if ((n == 0u) || (n > SERVICE_CMD_NAME_MAX_LEN) || bad) {
                st = SERVICE_PORT_ERR_PARAM;
            }
        }
        for (i = 0u; (i < s_cmd_count) && (st == SERVICE_PORT_OK); i++) {
            if (sp_name_equal(s_cmds[i].name, desc->name)) {
                st = SERVICE_PORT_ERR_DUPLICATE;
            }
        }
        if (st == SERVICE_PORT_OK) {
            s_cmds[s_cmd_count] = *desc;
            s_cmd_count++;
        }
    }
    return st;
}

service_port_status_t service_port_poll(uint32_t now_ms)
{
    service_port_status_t st = SERVICE_PORT_OK;

    if (!s_initialized) {
        st = SERVICE_PORT_ERR_PARAM;
    } else {
        s_now_ms = now_ms;
        sp_update_lockouts(now_ms);
        sp_poll_channel(SERVICE_CH_USB_CDC);
        sp_poll_channel(SERVICE_CH_UART3);
        sp_check_timers(now_ms);
        sp_publish();
    }
    return st;
}

service_port_status_t service_port_unlock(service_channel_t ch,
                                          const char *token,
                                          uint32_t token_len,
                                          uint32_t now_ms)
{
    service_port_status_t st = SERVICE_PORT_ERR_AUTH_FAIL;
    uint8_t digest[SERVICE_SHA256_DIGEST_BYTES];

    if ((!s_initialized) || (token == NULL) || (token_len == 0u) ||
        (token_len > SVC_TOKEN_MAX_LEN) || (!sp_channel_valid(ch))) {
        st = SERVICE_PORT_ERR_PARAM;
    } else {
        uint32_t idx = (uint32_t)ch;
        bool match = false;

        s_now_ms = now_ms;
        sp_update_lockouts(now_ms);

        if (s_lockout[idx]) {
            sp_log_unlock_fail(ch, "l");
            st = SERVICE_PORT_ERR_LOCKED;
        } else {
            if (s_cfg_valid && (!sp_hash_erased(s_cfg.unlock_token_hash)) &&
                (!sp_hash_blank(s_cfg.unlock_token_hash))) {
                /* token_len <= SVC_TOKEN_MAX_LEN (32) <= SHA input bound, token non-null. */
                (void)service_sha256((const uint8_t *)token, token_len, digest);
                match = service_sha256_ct_equal(digest, s_cfg.unlock_token_hash);
            }
            if (match) {
                /* Lead ruling 2: a new unlock takes the single holder slot. */
                s_holder_valid = true;
                s_holder = ch;
                s_holder_expires_ms = now_ms + SERVICE_PORT_UNLOCK_WINDOW_MS;
                s_fail_run[idx] = 0u;
                s_session.active_channel = ch;
                s_session.unlock_expires_ms = s_holder_expires_ms;
                s_session.unlocked = true;
                (void)safety_ctrl_set_unlock(true, SAFETY_SRC_SERVICE_PORT);
                st = SERVICE_PORT_OK;
            } else {
                sp_note_failure(ch);
                st = SERVICE_PORT_ERR_AUTH_FAIL;
            }
            sp_zero((char *)digest, SERVICE_SHA256_DIGEST_BYTES);
        }
    }
    if (s_initialized) {
        sp_publish();
    }
    return st;
}

/* Writer side: publish s_session. Called at the end of every public entry that can change it. */
static void sp_publish(void)
{
    uint32_t seq = atomic_load_explicit(&s_seq, memory_order_relaxed);

    seq &= ~1u;
    atomic_store_explicit(&s_seq, seq + 1u, memory_order_relaxed); /* odd: write in progress */
    atomic_thread_fence(memory_order_release);
    s_published = s_session;
    atomic_store_explicit(&s_seq, seq + 2u, memory_order_release); /* even: stable */
}



service_port_status_t service_port_get_session_status(service_session_status_t *out_status)
{
    service_port_status_t st = SERVICE_PORT_OK;

    /* WP6-03. The frozen contract (v1.2) has no SERVICE_PORT_ERR_STATE, so the
     * pre-init rejection uses SERVICE_PORT_ERR_PARAM. See design note. */
    if ((out_status == NULL) || (!s_initialized)) {
        st = SERVICE_PORT_ERR_PARAM;
    } else {
        uint32_t tries;
        bool got = false;

        for (tries = 0u; (tries < SERVICE_SEQLOCK_MAX_RETRIES) && (!got); tries++) {
            uint32_t s1 = atomic_load_explicit(&s_seq, memory_order_acquire);
            service_session_status_t tmp;
            uint32_t s2;

            tmp = s_published;
#if defined(KDI1_TEST_HOOKS)
            s_test_seq_attempts++;
            if (s_test_tear_seq || (s_test_tear_count > 0u)) {
                /* Host-test only: simulate a writer completing between the two reads. */
                if (s_test_tear_count > 0u) {
                    s_test_tear_count--;
                }
                atomic_store_explicit(&s_seq, s1 + 2u, memory_order_relaxed);
            }
#endif
            atomic_thread_fence(memory_order_acquire);
            s2 = atomic_load_explicit(&s_seq, memory_order_relaxed);
            if ((s1 == s2) && ((s1 & 1u) == 0u)) {
                *out_status = tmp;
                got = true;
            }
        }
        if (!got) {
            st = SERVICE_PORT_ERR_IO;
        }
    }
    return st;
}

/* ---------------- internal API ---------------- */

void service_port_set_reboot_hook(service_reboot_fn_t fn)
{
    s_reboot_hook = fn;
}

bool service_port_request_reboot(void)
{
    bool ran = false;

    if (s_reboot_hook != NULL) {
        s_reboot_hook();
        ran = true;
    }
    return ran;
}

bool service_port_set_config(const bsp_flash_cfg_block_t *blk)
{
    bool ok = false;

    if (blk != NULL) {
        uint32_t crc = sp_crc32((const uint8_t *)blk, BSP_CFG_CRC_PAYLOAD_BYTES);

        if ((blk->magic == BSP_FLASH_CFG_MAGIC) &&
            (blk->version == BSP_FLASH_CFG_VERSION) &&
            (crc == blk->crc32)) {
            s_cfg = *blk;
            s_cfg_valid = true;
            ok = true;
        } else {
            s_cfg_valid = false;
        }
    }
    return ok;
}

uint32_t service_port_now_ms(void)
{
    return s_now_ms;
}

bool service_port_channel_unlocked(service_channel_t ch)
{
    bool unlocked = false;

    if (sp_channel_valid(ch) && s_holder_valid && (s_holder == ch) &&
        (!sp_holder_expired(s_now_ms))) {
        unlocked = true;
    }
    return unlocked;
}

void service_port_consume_unlock(void)
{
    sp_clear_unlock();
    sp_refresh_unlock_view();
}

void service_port_mark_accepted(void)
{
    s_line_accepted = true;
}

void service_port_session_start(service_channel_t ch)
{
    if (sp_channel_valid(ch)) {
        s_session_active = true;
        s_session_ch = ch;
        s_session.last_rx_ms = s_now_ms;
        s_session.session_timed_out = false;
    }
}

bool service_port_lv_is_off(void)
{
    safety_state_t st = safety_ctrl_get_state();

    return (st == SAFETY_STATE_SAFE_OFF) || (st == SAFETY_STATE_STANDBY_LV_OFF) ||
           (st == SAFETY_STATE_FAULT_OFF);
}

uint32_t service_port_cmd_count(void)
{
    return s_cmd_count;
}

const service_cmd_desc_t *service_port_cmd_at(uint32_t index)
{
    const service_cmd_desc_t *d = NULL;

    if (index < s_cmd_count) {
        d = &s_cmds[index];
    }
    return d;
}

#if defined(KDI1_TEST_HOOKS)
/* Host-test only hooks for defensive branches that production traffic cannot reach. */
bool service_port_test_name_equal(const char *a, const char *b);
bool service_port_test_name_equal(const char *a, const char *b)
{
    return sp_name_equal(a, b);
}

void service_port_test_set_auth_fail_count(uint32_t v);
void service_port_test_set_auth_fail_count(uint32_t v)
{
    s_session.auth_fail_count = v;
}

void service_port_test_set_seq_odd(void);
void service_port_test_set_seq_odd(void)
{
    atomic_store_explicit(&s_seq, atomic_load_explicit(&s_seq, memory_order_relaxed) | 1u, memory_order_relaxed);
}

void service_port_test_set_initialized(bool v);
void service_port_test_set_initialized(bool v)
{
    s_initialized = v;
}
#endif /* KDI1_TEST_HOOKS */

#if defined(KDI1_TEST_HOOKS)
void service_port_test_tear_seq(bool v);
void service_port_test_tear_seq(bool v)
{
    s_test_tear_seq = v;
}
#endif

#if defined(KDI1_TEST_HOOKS)
void service_port_test_tear_seq_times(uint32_t n);
void service_port_test_tear_seq_times(uint32_t n)
{
    s_test_tear_count = n;
    s_test_seq_attempts = 0u;
}

uint32_t service_port_test_seq_attempts(void);
uint32_t service_port_test_seq_attempts(void)
{
    return s_test_seq_attempts;
}
#endif

#if defined(KDI1_TEST_HOOKS)
void service_port_test_zero(char *buf, uint32_t len);
void service_port_test_zero(char *buf, uint32_t len)
{
    sp_zero(buf, len);
}

bool service_port_test_hash_erased(const uint8_t hash[32]);
bool service_port_test_hash_erased(const uint8_t hash[32])
{
    return sp_hash_erased(hash);
}

bool service_port_test_hash_blank(const uint8_t hash[32]);
bool service_port_test_hash_blank(const uint8_t hash[32])
{
    return sp_hash_blank(hash);
}
#endif
