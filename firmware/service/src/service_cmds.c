/**
 * @file service_cmds.c
 * @brief WP6 v1 command set (architecture v1.5 section 15; EEPROM get only, CD-04).
 */

#include "service_hooks_cfg.h"
#include "service_cmds.h"

#include <stddef.h>
#include <stdint.h>

#include "can_inv_if.h"
#include "eth_if.h"
#include "safety_ctrl.h"
#include "service_internal.h"
#include "supervision_if.h"
#include "telemetry_if.h"
#include "vbat_telemetry_if.h"

#define SC_LINE_BYTES (160u)

typedef struct {
    char     buf[SC_LINE_BYTES];
    uint32_t len;
} sc_out_t;

static void sc_putc(sc_out_t *o, char c)
{
    /* Callers bound their output below SC_LINE_BYTES, so there is always room. */
    o->buf[o->len] = c;
    o->len++;
}

static void sc_puts(sc_out_t *o, const char *s)
{
    uint32_t i = 0u;

    while (s[i] != '\0') {
        sc_putc(o, s[i]);
        i++;
    }
}

static void sc_put_u32(sc_out_t *o, uint32_t v)
{
    char tmp[10];
    uint32_t n = 0u;
    uint32_t rest = v;

    do {
        tmp[n] = (char)(uint8_t)((uint8_t)'0' + (uint8_t)(rest % 10u));
        n++;
        rest /= 10u;
    } while (rest != 0u); /* uint32 has at most 10 digits */
    while (n > 0u) {
        n--;
        sc_putc(o, tmp[n]);
    }
}

static void sc_put_i32(sc_out_t *o, int32_t v)
{
    if (v < 0) {
        sc_putc(o, '-');
        sc_put_u32(o, (uint32_t)(-(v + 1)) + 1u);
    } else {
        sc_put_u32(o, (uint32_t)v);
    }
}

static void sc_put_hex16(sc_out_t *o, uint16_t v)
{
    static const char digits[16] = { '0', '1', '2', '3', '4', '5', '6', '7',
                                     '8', '9', 'a', 'b', 'c', 'd', 'e', 'f' };
    uint32_t shift;

    sc_puts(o, "0x");
    for (shift = 0u; shift < 16u; shift += 4u) {
        uint32_t nib = ((uint32_t)v >> (12u - shift)) & 0xFu;
        sc_putc(o, digits[nib]);
    }
}

static void sc_emit(sc_out_t *o, service_channel_t ch, service_write_fn_t write)
{
    o->buf[o->len] = '\0';
    service_reply(ch, write, o->buf);
}

static bool sc_eq(const char *a, const char *b)
{
    uint32_t i = 0u;
    bool eq = true;
    bool done = false;

    /* Tokens come from a line shorter than SERVICE_PORT_MAX_LINE_BYTES, so both
     * strings terminate inside the bound. */
    while (!done) { /* both strings are NUL-terminated tokens */
        if (a[i] != b[i]) {
            eq = false;
            done = true;
        } else if (a[i] == '\0') {
            done = true;
        } else {
            i++;
        }
    }
    return eq;
}

static uint32_t sc_len(const char *s)
{
    uint32_t n = 0u;

    /* Bounded by the line length; stops at SVC_TOKEN_MAX_LEN + 1. */
    while ((n <= SVC_TOKEN_MAX_LEN) && (s[n] != '\0')) {
        n++;
    }
    return n;
}

/* Parse unsigned decimal, at most 10 digits, no overflow. */
static bool sc_parse_u32(const char *s, uint32_t *out)
{
    uint32_t v = 0u;
    uint32_t i = 0u;
    bool ok = true;

    while (ok && (s[i] != '\0')) {
        /* WP6-04: digits only; leading zeros rejected except for "0" itself. */
        if ((s[i] < '0') || (s[i] > '9') || ((i > 0u) && (s[0] == '0'))) {
            ok = false;
        } else {
            uint8_t d8 = (uint8_t)((uint8_t)s[i] - (uint8_t)'0');
            uint32_t d = d8;
            if (v > ((0xFFFFFFFFu - d) / 10u)) {
                ok = false;
            } else {
                v = (v * 10u) + d;
            }
            i++;
        }
    }
    if (i == 0u) {
        ok = false; /* empty argument */
    }
    if (ok) {
        *out = v;
    }
    return ok;
}

static service_port_status_t sc_usage(service_channel_t ch, service_write_fn_t write, const char *usage)
{
    service_reply(ch, write, usage);
    return SERVICE_PORT_ERR_PARAM;
}

static service_port_status_t cmd_help(service_channel_t ch, uint32_t argc,
                                      const char * const *argv, service_write_fn_t write)
{
    service_port_status_t st = SERVICE_PORT_OK;

    (void)argv;
    if (argc != 1u) {
        st = sc_usage(ch, write, "usage: help");
    } else {
        uint32_t i;
        for (i = 0u; i < service_port_cmd_count(); i++) {
            const service_cmd_desc_t *d = service_port_cmd_at(i);
            sc_out_t o = { { 0 }, 0u };

            sc_puts(&o, d->name);
            sc_puts(&o, ": ");
            if (d->help != NULL) {
                sc_puts(&o, d->help);
            }
            sc_emit(&o, ch, write);
        }
        service_port_mark_accepted();
    }
    return st;
}

static service_port_status_t cmd_info(service_channel_t ch, uint32_t argc,
                                      const char * const *argv, service_write_fn_t write)
{
    service_port_status_t st = SERVICE_PORT_OK;
    telemetry_snapshot_t snap;
    sc_out_t o = { { 0 }, 0u };

    (void)argv;
    if (argc != 1u) {
        st = sc_usage(ch, write, "usage: info");
    } else {
        /* telemetry_if_get_snapshot() fails only on a NULL pointer. */
        (void)telemetry_if_get_snapshot(&snap);
        sc_puts(&o, "kdi1 uptime_ms=");
        sc_put_u32(&o, snap.uptime_ms);
        sc_puts(&o, " reset_reason=");
        sc_put_u32(&o, snap.reset_reason_mask);
        sc_emit(&o, ch, write);
        service_port_mark_accepted();
    }
    return st;
}

static service_port_status_t cmd_status(service_channel_t ch, uint32_t argc,
                                        const char * const *argv, service_write_fn_t write)
{
    service_port_status_t st = SERVICE_PORT_OK;
    telemetry_snapshot_t snap;
    sc_out_t o = { { 0 }, 0u };

    (void)argv;
    if (argc != 1u) {
        st = sc_usage(ch, write, "usage: status");
    } else {
        /* telemetry_if_get_snapshot() fails only on a NULL pointer. */
        (void)telemetry_if_get_snapshot(&snap);
        sc_puts(&o, "safety_state=");
        sc_put_u32(&o, (uint32_t)snap.safety.state);
        sc_puts(&o, " vbat_mv=");
        sc_put_u32(&o, snap.vbat.vbat_median_mv);
        sc_puts(&o, " inv_state=");
        sc_put_u32(&o, (uint32_t)snap.can_inv.inv_state);
        sc_puts(&o, " eth_link=");
        sc_put_u32(&o, (uint32_t)snap.eth.link_state);
        sc_emit(&o, ch, write);
        service_port_mark_accepted();
    }
    return st;
}

static service_port_status_t cmd_unlock(service_channel_t ch, uint32_t argc,
                                        const char * const *argv, service_write_fn_t write)
{
    service_port_status_t st;

    if (argc != 2u) {
        st = sc_usage(ch, write, "usage: unlock <token>");
    } else {
        st = service_port_unlock(ch, argv[1], sc_len(argv[1]), service_port_now_ms());
        if (st == SERVICE_PORT_OK) {
            service_reply(ch, write, "ok: unlocked for 5000 ms");
            service_port_mark_accepted();
        } else if (st == SERVICE_PORT_ERR_LOCKED) {
            service_reply(ch, write, "err: unlock locked out");
        } else {
            /* Generic failure: the token is never echoed. */
            service_reply(ch, write, "err: unlock failed");
        }
    }
    return st;
}

static service_port_status_t cmd_lv(service_channel_t ch, uint32_t argc,
                                    const char * const *argv, service_write_fn_t write)
{
    service_port_status_t st = SERVICE_PORT_OK;
    bool is_on = false;
    bool is_off = false;

    if (argc == 2u) {
        is_on = sc_eq(argv[1], "on");
        is_off = sc_eq(argv[1], "off");
    }
    if (is_on) {
        /* Lead ruling 2: only the channel holding the unlock, within 5 s. */
        if (!service_port_channel_unlocked(ch)) {
            service_reply(ch, write, "err: locked, unlock first on this channel");
            st = SERVICE_PORT_ERR_LOCKED;
        } else {
            bool accepted = safety_ctrl_request(SAFETY_REQ_ENABLE, SAFETY_SRC_SERVICE_PORT);

            service_port_consume_unlock();
            if (accepted) {
                service_reply(ch, write, "ok: lv enable requested");
                service_port_session_start(ch);
                service_port_mark_accepted();
            } else {
                service_reply(ch, write, "err: lv enable refused");
                st = SERVICE_PORT_ERR_IO;
            }
        }
    } else if (is_off) {
        if (safety_ctrl_request(SAFETY_REQ_DISABLE, SAFETY_SRC_SERVICE_PORT)) {
            service_reply(ch, write, "ok: lv disable requested");
            service_port_mark_accepted();
        } else {
            service_reply(ch, write, "err: lv disable refused");
            st = SERVICE_PORT_ERR_IO;
        }
    } else {
        st = sc_usage(ch, write, "usage: lv on|off");
    }
    return st;
}

static service_port_status_t cmd_fault(service_channel_t ch, uint32_t argc,
                                       const char * const *argv, service_write_fn_t write)
{
    service_port_status_t st = SERVICE_PORT_OK;

    if ((argc != 2u) || (!sc_eq(argv[1], "clear"))) {
        st = sc_usage(ch, write, "usage: fault clear");
    } else if (safety_ctrl_clear_fault(SAFETY_SRC_SERVICE_PORT)) {
        service_reply(ch, write, "ok: fault clear requested");
        service_port_mark_accepted();
    } else {
        service_reply(ch, write, "err: fault clear refused");
        st = SERVICE_PORT_ERR_IO;
    }
    return st;
}

static service_port_status_t cmd_inv(service_channel_t ch, uint32_t argc,
                                     const char * const *argv, service_write_fn_t write)
{
    service_port_status_t st = SERVICE_PORT_OK;

    if ((argc >= 2u) && sc_eq(argv[1], "eeprom") && (argc >= 3u) && sc_eq(argv[2], "set")) {
        /* CD-04: "inv eeprom set" is not offered; rejected as an unknown command. */
        service_reply(ch, write, "err: unknown command");
        st = SERVICE_PORT_ERR_UNKNOWN_CMD;
    } else if ((argc >= 3u) && sc_eq(argv[1], "cmd")) {
        if (sc_eq(argv[2], "disable")) {
            /* can_inv_request_disable() always succeeds (non-blocking request). */
            (void)can_inv_request_disable();
            service_reply(ch, write, "ok: inverter disable requested");
            service_port_mark_accepted();
        } else if (sc_eq(argv[2], "clear")) {
            if (can_inv_request_clear_faults() == CAN_INV_OK) {
                service_reply(ch, write, "ok: inverter clear faults requested");
                service_port_mark_accepted();
            } else {
                service_reply(ch, write, "err: inverter clear faults refused");
                st = SERVICE_PORT_ERR_IO;
            }
        } else if (sc_eq(argv[2], "torque") || sc_eq(argv[2], "vel") ||
                   sc_eq(argv[2], "velocity")) {
            /* D5: torque/velocity commands are rejected everywhere. */
            service_reply(ch, write, "err: torque/velocity commands rejected (D5)");
            st = SERVICE_PORT_ERR_UNKNOWN_CMD;
        } else {
            service_reply(ch, write, "err: unknown command");
            st = SERVICE_PORT_ERR_UNKNOWN_CMD;
        }
    } else if ((argc == 4u) && sc_eq(argv[1], "eeprom") && sc_eq(argv[2], "get")) {
        uint32_t id = 0u;

        if ((!sc_parse_u32(argv[3], &id)) || (id > 255u)) {
            st = sc_usage(ch, write, "usage: inv eeprom get <0..255>");
        } else {
            int32_t value = 0;
            can_inv_status_t cs = can_inv_eeprom_get((uint8_t)id, &value, SERVICE_EEPROM_TIMEOUT_MS);

            if (cs == CAN_INV_OK) {
                sc_out_t o = { { 0 }, 0u };
                sc_puts(&o, "eeprom ");
                sc_put_u32(&o, id);
                sc_puts(&o, " = ");
                sc_put_i32(&o, value);
                sc_emit(&o, ch, write);
                service_port_mark_accepted();
            } else {
                service_reply(ch, write, "err: eeprom read failed");
                st = SERVICE_PORT_ERR_IO;
            }
        }
    } else {
        st = sc_usage(ch, write, "usage: inv cmd <disable|clear> | inv eeprom get <id>");
    }
    return st;
}

static service_port_status_t cmd_can(service_channel_t ch, uint32_t argc,
                                     const char * const *argv, service_write_fn_t write)
{
    service_port_status_t st = SERVICE_PORT_OK;

    if ((argc == 2u) && sc_eq(argv[1], "stats")) {
        can_inv_snapshot_t snap;

        /* can_inv_get_snapshot() fails only on a NULL pointer. */
        (void)can_inv_get_snapshot(&snap);
        {
            sc_out_t o = { { 0 }, 0u };
            sc_puts(&o, "bitrate=");
            sc_put_u32(&o, snap.bitrate_bps);
            sc_puts(&o, " rx=");
            sc_put_u32(&o, snap.rx_frame_count);
            sc_puts(&o, " tx=");
            sc_put_u32(&o, snap.tx_frame_count);
            sc_puts(&o, " bus_off=");
            sc_put_u32(&o, snap.bus_off_count);
            sc_emit(&o, ch, write);
            service_port_mark_accepted();
        }
    } else if ((argc == 4u) && sc_eq(argv[1], "config")) {
        uint32_t rate = 0u;
        bool fd;
        bool mode_ok = true;

        if (sc_eq(argv[3], "classic")) {
            fd = false;
        } else if (sc_eq(argv[3], "fd")) {
            fd = true;
        } else {
            fd = false;
            mode_ok = false;
        }
        if ((!sc_parse_u32(argv[2], &rate)) || (!mode_ok)) {
            st = sc_usage(ch, write, "usage: can config <125000|250000|500000|1000000> <classic|fd>");
        } else {
            can_inv_bus_cfg_t cfg;
            can_inv_status_t cs;
            bool lv_off = service_port_lv_is_off();

            cfg.bitrate_bps = (can_inv_bitrate_t)rate;
            cfg.fd_enable = fd;
            /* WP4 also cross-checks safety_ctrl_get_state() itself. */
            cs = can_inv_set_bus_config(&cfg, lv_off);
            if (cs == CAN_INV_OK) {
                /* Persistence into the WP1 flash config block has no WP6 write API yet. */
                service_reply(ch, write, "ok: can config applied (not persisted)");
                service_port_mark_accepted();
            } else if (cs == CAN_INV_ERR_LV_NOT_OFF) {
                service_reply(ch, write, "refused: LV feed not off");
                st = SERVICE_PORT_ERR_LOCKED;
            } else {
                service_reply(ch, write, "err: can config rejected");
                st = SERVICE_PORT_ERR_PARAM;
            }
        }
    } else {
        st = sc_usage(ch, write, "usage: can stats | can config <rate> <classic|fd>");
    }
    return st;
}

static service_port_status_t cmd_vbat(service_channel_t ch, uint32_t argc,
                                      const char * const *argv, service_write_fn_t write)
{
    service_port_status_t st = SERVICE_PORT_OK;

    if ((argc != 3u) || (!sc_eq(argv[1], "cal"))) {
        st = sc_usage(ch, write, "usage: vbat cal <ref_mv>");
    } else {
        uint32_t ref = 0u;

        if ((!sc_parse_u32(argv[2], &ref)) || (ref == 0u)) {
            st = sc_usage(ch, write, "usage: vbat cal <ref_mv>");
        } else {
            uint32_t gain = 0u;
            /* Contracts v1.2 (KC-02): compute_cal takes no lv_is_off; WP3 checks LV itself. */
            vbat_tel_status_t vs = vbat_telemetry_compute_cal(ref, &gain);

            if (vs == VBAT_TEL_OK) {
                vs = vbat_telemetry_set_cal(gain, true);
            }
            if (vs == VBAT_TEL_OK) {
                sc_out_t o = { { 0 }, 0u };
                sc_puts(&o, "ok: vbat gain_ppm=");
                sc_put_u32(&o, gain);
                sc_emit(&o, ch, write);
                service_port_mark_accepted();
            } else if (vs == VBAT_TEL_ERR_LV_NOT_OFF) {
                service_reply(ch, write, "refused: LV feed not off");
                st = SERVICE_PORT_ERR_LOCKED;
            } else {
                service_reply(ch, write, "err: vbat calibration failed");
                st = SERVICE_PORT_ERR_IO;
            }
        }
    }
    return st;
}

static service_port_status_t cmd_phy(service_channel_t ch, uint32_t argc,
                                     const char * const *argv, service_write_fn_t write)
{
    service_port_status_t st = SERVICE_PORT_OK;

    if ((argc == 2u) && sc_eq(argv[1], "dump")) {
        uint32_t reg;

        for (reg = 0u; reg < 32u; reg++) {
            uint16_t val = 0u;

            if (eth_if_phy_read_reg((uint8_t)reg, &val) == ETH_IF_OK) {
                sc_out_t o = { { 0 }, 0u };
                sc_puts(&o, "reg ");
                sc_put_u32(&o, reg);
                sc_puts(&o, " = ");
                sc_put_hex16(&o, val);
                sc_emit(&o, ch, write);
            } else {
                service_reply(ch, write, "err: phy read failed");
                st = SERVICE_PORT_ERR_IO;
            }
        }
        if (st == SERVICE_PORT_OK) {
            service_port_mark_accepted();
        }
    } else if ((argc == 3u) && sc_eq(argv[1], "role")) {
        eth_role_t role;
        bool role_ok = true;

        if (sc_eq(argv[2], "leader")) {
            role = ETH_ROLE_LEADER;
        } else if (sc_eq(argv[2], "follower")) {
            role = ETH_ROLE_FOLLOWER;
        } else {
            role = ETH_ROLE_FOLLOWER;
            role_ok = false;
        }
        if (!role_ok) {
            st = sc_usage(ch, write, "usage: phy role <leader|follower>");
        } else {
            /* Role already validated, so eth_if_set_role() cannot reject it. */
            (void)eth_if_set_role(role);
            service_reply(ch, write, "ok: phy role set");
            service_port_mark_accepted();
        }
    } else {
        st = sc_usage(ch, write, "usage: phy dump | phy role <leader|follower>");
    }
    return st;
}

static service_port_status_t cmd_gpio(service_channel_t ch, uint32_t argc,
                                      const char * const *argv, service_write_fn_t write)
{
    service_port_status_t st = SERVICE_PORT_OK;
    telemetry_snapshot_t snap;

    (void)argv;
    if (argc != 1u) {
        st = sc_usage(ch, write, "usage: gpio");
    } else {
        /* telemetry_if_get_snapshot() fails only on a NULL pointer. */
        (void)telemetry_if_get_snapshot(&snap);
        sc_out_t o = { { 0 }, 0u };
        /* Raw PE2..PE4 inputs only; never driven (architecture v1.5 section 22.0 A1). */
        sc_puts(&o, "gpio raw=");
        sc_put_u32(&o, snap.ext_gpio_raw_mask & 0x7u);
        sc_emit(&o, ch, write);
        service_port_mark_accepted();
    }
    return st;
}

static service_port_status_t cmd_log(service_channel_t ch, uint32_t argc,
                                     const char * const *argv, service_write_fn_t write)
{
    service_port_status_t st = SERVICE_PORT_OK;

    if ((argc != 3u) || (!sc_eq(argv[1], "level"))) {
        st = sc_usage(ch, write, "usage: log level <0..3>");
    } else {
        uint32_t lvl = 0u;

        if ((!sc_parse_u32(argv[2], &lvl)) || (lvl > 3u)) {
            st = sc_usage(ch, write, "usage: log level <0..3>");
        } else {
            /* lvl <= 3 is a valid supervision_log_level_t. */
            (void)supervision_log_set_level((supervision_log_level_t)lvl);
            service_reply(ch, write, "ok: log level set");
            service_port_mark_accepted();
        }
    }
    return st;
}

static service_port_status_t cmd_reboot(service_channel_t ch, uint32_t argc,
                                        const char * const *argv, service_write_fn_t write)
{
    service_port_status_t st = SERVICE_PORT_OK;

    (void)argv;
    if (argc != 1u) {
        st = sc_usage(ch, write, "usage: reboot");
    } else {
        service_reply(ch, write, "ok: reboot requested");
        (void)service_port_request_reboot();
        service_port_mark_accepted();
    }
    return st;
}

static service_port_status_t cmd_dfu(service_channel_t ch, uint32_t argc,
                                     const char * const *argv, service_write_fn_t write)
{
    (void)argc;
    (void)argv;
    service_reply(ch, write, "err: dfu unsupported in v1");
    return SERVICE_PORT_ERR_UNKNOWN_CMD;
}

#define SERVICE_BUILTIN_CMD_COUNT ((uint32_t)(sizeof(s_builtin) / sizeof(s_builtin[0])))

service_port_status_t service_cmds_register_all(void)
{
    service_port_status_t st = SERVICE_PORT_OK;
    static const service_cmd_desc_t s_builtin[] = {
        { "help",   "list commands",                                   cmd_help },
        { "info",   "version, reset reason, uptime",                   cmd_info },
        { "status", "LV, VBAT, inverter, CAN, ETH status",             cmd_status },
        { "unlock", "unlock <token>: open 5 s window for lv on (D7)",  cmd_unlock },
        { "lv",     "lv on | lv off",                                  cmd_lv },
        { "fault",  "fault clear (service port only)",                 cmd_fault },
        { "inv",    "inv cmd <disable|clear> | inv eeprom get <id>",   cmd_inv },
        { "can",    "can stats | can config <rate> <classic|fd>",      cmd_can },
        { "vbat",   "vbat cal <ref_mv> (LV off only)",                 cmd_vbat },
        { "phy",    "phy dump | phy role <leader|follower>",           cmd_phy },
        { "gpio",   "raw PE2-PE4 input bits",                          cmd_gpio },
        { "log",    "log level <0..3>",                                cmd_log },
        { "reboot", "software reset (LV feed stays off)",              cmd_reboot },
        { "dfu",    "unsupported in v1 (D8)",                          cmd_dfu }
    };
    uint32_t i;

    for (i = 0u; (i < SERVICE_BUILTIN_CMD_COUNT) && (st == SERVICE_PORT_OK); i++) {
        st = service_port_register_cmd(&s_builtin[i]);
    }
    return st;
}
