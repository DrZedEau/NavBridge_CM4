/* SPDX-License-Identifier: GPL-2.0-only
 *
 * The USB link with the Raspberry Pi, protocol 1 (see host.h and PROTOCOL.md).
 */
#include "host.h"
#include "board.h"
#include "buttons.h"
#include "carclock.h"
#include "cdc_menu.h"
#include "cdchanger.h"
#include "config.h"
#include "csync.h"
#include "events.h"
#include "flash.h"
#include "hardware.h"
#include "ibus.h"
#include "layout.h"
#include "pdc.h"
#include "power.h"
#include "put.h"
#include "usb_cdc.h"

#define LINE_MAX 160u  /* room for IBUS SEND with a 75-byte frame in hex */
#define DFU_FLUSH_MS 200u
#define CAPS "pdc,clock,menu,changer,monitor"

static char line[LINE_MAX];
static uint32_t line_len;
static uint8_t line_bad;     /* too long, or a byte that is not printable ASCII */
static uint8_t rx[32];       /* read from USB, not yet taken into a line */
static uint32_t rx_len, rx_pos;
static char reply_buf[768];  /* OK STATUS: about 700 bytes with every counter at 10 digits */
static uint32_t reply_len;   /* a reply waiting for room in USB */
static uint8_t monitor;      /* IBUS MONITOR ON */
static uint8_t menu;         /* MENU ON */
static uint8_t port_open;    /* the Pi has the port open (DTR) */
static uint32_t port_session;

static const char *const pdc_names[] = { "off", "on", "asking" };

/* "2026-11-26T19:46" */
static char *put_minute(char *p, const carclock_minute_t *m)
{
    const uint32_t fields[] = { m->month, m->day, m->hour, m->minute };
    static const char before[] = "--T:";
    p = put_u32(p, m->year);
    for (uint32_t i = 0; i < 4u; i++) {
        *p++ = before[i];
        *p++ = (char)('0' + fields[i] / 10u);
        *p++ = (char)('0' + fields[i] % 10u);
    }
    return p;
}

static char *put_hex32(char *p, uint32_t value)
{
    for (int shift = 28; shift >= 0; shift -= 4) {
        *p++ = "0123456789ABCDEF"[(value >> shift) & 0xFu];
    }
    return p;
}

/* TIM1 ticks as microseconds with 2 decimals. */
static char *put_us(char *p, uint32_t ticks)
{
    const uint32_t centi = (ticks * 100u + CSYNC_TICKS_PER_US / 2u) / CSYNC_TICKS_PER_US;
    p = put_u32(p, centi / 100u);
    *p++ = '.';
    *p++ = (char)('0' + (centi / 10u) % 10u);
    *p++ = (char)('0' + centi % 10u);
    return put_str(p, "us");
}

static char *put_bus(char *p, const char *name, uint32_t bus)
{
    ibus_stats_t s;
    ibus_get_stats(bus, &s);
    p = put_str(p, name);
    p = put_str(p, "=rx:");
    p = put_u32(p, s.rx_frames);
    p = put_str(p, ",tx:");
    p = put_u32(p, s.tx_frames);
    p = put_str(p, ",err:");
    p = put_u32(p, s.rx_errors);
    p = put_str(p, ",bad:");
    p = put_u32(p, s.bad_frames);
    p = put_str(p, ",col:");
    p = put_u32(p, s.collisions);
    p = put_str(p, ",tmo:");
    p = put_u32(p, s.echo_timeouts);
    p = put_str(p, ",drop:");
    p = put_u32(p, s.tx_dropped);
    p = put_str(p, ",q:");
    p = put_u32(p, s.queued);
    p = put_str(p, ",bytes:");
    p = put_u32(p, s.rx_bytes);
    return p;
}

/* Sends the reply in reply_buf, up to end. If USB has no room, it waits there, and
 * nothing else is read or sent until it is out. */
static void reply_end(char *end)
{
    *end++ = '\n';
    reply_len = (uint32_t)(end - reply_buf);
    if (usb_cdc_write(reply_buf, reply_len)) {
        reply_len = 0;
    }
}

static void reply(const char *text)
{
    reply_end(put_str(reply_buf, text));
}

static void reply_err(const char *command, const char *code)
{
    char *p = put_str(put_str(reply_buf, "ERR "), command);
    *p++ = ' ';
    reply_end(put_str(p, code));
}

static int write_line(const char *text, uint32_t len)
{
    return usb_cdc_write(text, len);
}

/* EVT lines wait for HELLO, and for the reply in progress. */
int host_menu_event(const char *text)
{
    char out[72];
    if (!events_on() || reply_len != 0u) {
        return 0;
    }
    char *p = put_str(out, text);
    *p++ = '\n';
    return usb_cdc_write(out, (uint32_t)(p - out));
}

void host_report_frame(uint32_t bus, const uint8_t *frame, uint32_t len)
{
    char out[32 + 2u * IBUS_MAX_FRAME];

    if (!monitor || reply_len != 0u) {
        return;
    }
    char *p = put_str(out, bus == IBUS_CAR ? "DBG IBUS1 RX " : "DBG IBUS2 RX ");
    p = put_u32(p, board_millis());
    *p++ = ' ';
    for (uint32_t i = 0; i < len; i++) {
        p = put_hex8(p, frame[i]);
    }
    *p++ = '\n';
    (void)usb_cdc_write(out, (uint32_t)(p - out));  /* dropped whole if USB is full */
}

static int same(const char *a, const char *b)
{
    for (; *a != '\0' && *b != '\0'; a++, b++) {
        char c = *a;
        if (c >= 'a' && c <= 'z') {
            c = (char)(c - 'a' + 'A');
        }
        if (c != *b) {
            return 0;
        }
    }
    return *a == *b;
}

/* If text's first word is word (any case): what follows its space, or "" if nothing does.
 * Otherwise 0. */
static const char *after(const char *text, const char *word)
{
    for (; *word != '\0'; text++, word++) {
        char c = *text;
        if (c >= 'a' && c <= 'z') {
            c = (char)(c - 'a' + 'A');
        }
        if (c != *word) {
            return 0;
        }
    }
    return *text == '\0' ? text : *text == ' ' ? text + 1 : 0;
}

/* The whole of text as a number of 1 to 4 digits, or -1. */
static int32_t number(const char *text)
{
    int32_t n = 0;
    const char *s = text;
    for (; *s >= '0' && *s <= '9' && s - text < 4; s++) {
        n = n * 10 + (*s - '0');
    }
    return s == text || *s != '\0' ? -1 : n;
}

static int no_args(const char *arg, const char *command)
{
    if (*arg != '\0') {
        reply_err(command, "syntax");
        return 0;
    }
    return 1;
}

/* PDC, MENU and IBUS MONITOR: off when a session starts and when it ends. */
static void session_settings_off(void)
{
    pdc_enable(0);
    cdc_menu_host(0);
    menu = 0;
    monitor = 0;
}

static void cmd_hello(const char *arg)
{
    const int32_t proto = number(arg);
    if (proto < 0) {
        reply_err("HELLO", "syntax");
    } else if (proto != 1) {
        reply("ERR HELLO version proto=1");
    } else {
        session_settings_off();
        events_start();  /* sent by host_poll, after this reply */
        reply("OK HELLO proto=1 fw=" FW_VERSION " board=cm4 caps=" CAPS);
    }
}

static void cmd_state(const char *arg)
{
    if (no_args(arg, "STATE")) {
        events_resend();
        reply("OK STATE");
    }
}

static void cmd_ping(const char *arg)
{
    if (no_args(arg, "PING")) {
        reply_end(put_u32(put_str(reply_buf, "OK PING up="), board_millis()));
    }
}

static void cmd_version(const char *arg)
{
    if (no_args(arg, "VERSION")) {
        reply("VERSION NavBridge-CM4 " FW_VERSION);
    }
}

static void cmd_dfu(const char *arg)
{
    if (!no_args(arg, "DFU")) {
        return;
    }
    reply("DFU OK");
    /* Let "DFU OK" reach the Pi if it is reading. */
    const uint32_t start = board_millis();
    while (!usb_cdc_tx_empty() && board_millis() - start < DFU_FLUSH_MS) {
        usb_cdc_poll();
    }
    /* Without valid firmware info the bootloader stays in update mode, across resets too,
     * until a complete new firmware is written. */
    (void)app_info_clear();
    PWR->BKP1R = BOOTLOADER_REQUEST;
    hw_prepare_bootloader();
    board_jump(BOOTLOADER_BASE);
}

static void cmd_status(const char *arg)
{
    if (!no_args(arg, "STATUS")) {
        return;
    }
    csync_status_t cs;
    csync_get_status(&cs);

    char *p = put_str(reply_buf, "OK STATUS cm=");
    p = put_str(p, power_cm_on() ? "on" : "off");
    p = put_str(p, " buck=");
    p = put_str(p, hw_buck_on() ? "on" : "off");
    p = put_str(p, " rgb=");
    p = put_str(p, hw_rgb() == RGB_RPI ? "rpi" : "nav");
    p = put_str(p, " btnkept=");
    p = put_u32(p, buttons_kept());
    static const char *const changer[] = { "off", "wait", "on", "real" };
    p = put_str(p, " changer=");
    p = put_str(p, changer[cdchanger_state()]);
    p = put_str(p, " pdc=");
    p = put_str(p, pdc_names[pdc_state()]);
    p = put_str(p, " clock=");
    p = put_str(p, carclock_waiting() ? "waiting" : "idle");
    p = put_str(p, " evtdrop=");
    p = put_u32(p, events_dropped());
    p = put_str(p, " lin=");
    p = put_str(p, ibus_lin_on() ? "on" : "off");
    p = put_str(p, " idle=");
    p = put_u32(p, ibus_idle_ms() / 1000u);
    p = put_str(p, "s sleepfail=");
    p = put_u32(p, ibus_sleep_failures());
    p = put_str(p, " csync=");
    p = put_str(p, !cs.enabled ? "off" : cs.locked ? "locked" : "searching");
    if (cs.locked) {
        p = put_str(p, " line=");
        p = put_us(p, cs.period_ticks);
        p = put_str(p, " sync=");
        p = put_us(p, cs.sync_ticks);
        p = put_str(p, " broad=");
        p = put_us(p, cs.broad_ticks);
    }
    p = put_str(p, " vsync=");
    p = put_str(p, cs.vsync_seen ? "yes" : "no");
    /* Since the previous STATUS: where VSYNC edges fell in the line (TIM1 ticks), how they
     * were applied, and the spread of the measured line period. */
    p = put_str(p, " filter=");
    p = put_u32(p, cs.filter);
    p = put_str(p, " vspos=");
    p = put_u32(p, cs.vs_pos_min);
    p = put_str(p, "..");
    p = put_u32(p, cs.vs_pos_max);
    p = put_str(p, " vsnow=");
    p = put_u32(p, cs.vs_now);
    p = put_str(p, " vsnext=");
    p = put_u32(p, cs.vs_next);
    p = put_str(p, " vswait=");
    p = put_u32(p, cs.vs_waited);
    p = put_str(p, " period=");
    p = put_u32(p, cs.period_min);
    p = put_str(p, "..");
    p = put_u32(p, cs.period_max);
    p = put_str(p, " locks=");
    p = put_u32(p, cs.locks);
    p = put_str(p, " losses=");
    p = put_u32(p, cs.losses);
    p = put_str(p, " ");
    p = put_bus(p, "ibus1", IBUS_CAR);
    p = put_str(p, " ");
    p = put_bus(p, "ibus2", IBUS_NAV);
    p = put_str(p, " boot0=");
    p = put_str(p, board_boot0_pin_enabled() ? "pin" : "ignored");
    p = put_str(p, " up=");
    p = put_u32(p, board_millis());
    reply_end(p);
}

static void cmd_diag(const char *arg)
{
    if (!no_args(arg, "DIAG")) {
        return;
    }
    /* Backup register check (16 bits kept): BKP3R is not used by anything else. */
    const uint32_t before = PWR->BKP3R;
    PWR->BKP3R = 0xA5C3u;
    const uint32_t readback = PWR->BKP3R & 0xFFFFu;
    PWR->BKP3R = before;

    char *p = put_str(reply_buf, "OK DIAG resetflags=");
    p = put_hex32(p, board_reset_flags());
    p = put_str(p, " csr2=");
    p = put_hex32(p, RCC->CSR2);
    p = put_str(p, " bkp0=");
    p = put_hex32(p, PWR->BKP0R);
    p = put_str(p, " bkp1=");
    p = put_hex32(p, PWR->BKP1R);
    p = put_str(p, " bkptest=");
    p = put_str(p, readback == 0xA5C3u ? "ok" : "fail");
    p = put_str(p, " optr=");
    p = put_hex32(p, FLASH->OPTR);
    reply_end(p);
}

static void cmd_rgb(const char *arg)
{
    if (same(arg, "RPI") || same(arg, "NAV")) {
        /* The USB port only exists while the CM is running, so the Pi picture makes sense. */
        hw_set_rgb(same(arg, "RPI") ? RGB_RPI : RGB_NAV);
    } else if (*arg != '\0') {
        reply_err("RGB", "syntax");
        return;
    }
    reply(hw_rgb() == RGB_RPI ? "OK RGB source=rpi" : "OK RGB source=nav");
}

static void cmd_pdc(const char *arg)
{
    if (!same(arg, "ON") && !same(arg, "OFF")) {
        reply_err("PDC", "syntax");
        return;
    }
    pdc_enable(same(arg, "ON"));
    reply_end(put_str(put_str(reply_buf, "OK PDC state="), pdc_names[pdc_state()]));
}

/* "YYYY-MM-DD HH:MM:SS", whatever the values. */
static int time_shape(const char *s)
{
    static const char shape[] = "0000-00-00 00:00:00";
    for (uint32_t i = 0; i < sizeof shape - 1u; i++) {
        if (shape[i] == '0' ? s[i] < '0' || s[i] > '9' : s[i] != shape[i]) {
            return 0;
        }
    }
    return s[sizeof shape - 1u] == '\0';
}

/* The Pi's local time, for the car's clock at the next minute (carclock.h). */
static void cmd_time(const char *arg)
{
    carclock_minute_t m;
    uint32_t wait_ms;

    if (!time_shape(arg)) {
        reply_err("TIME", "syntax");
    } else if (!carclock_set(arg, board_millis(), &m, &wait_ms)) {
        reply_err("TIME", "range");
    } else {
        char *p = put_minute(put_str(reply_buf, "OK TIME at="), &m);
        reply_end(put_u32(put_str(p, " wait="), wait_ms / 1000u));
    }
}

static void cmd_menu(const char *arg)
{
    const char *value = after(arg, "VALUE");
    if (same(arg, "ON") || same(arg, "OFF")) {
        const int on = same(arg, "ON");
        if (on && !events_on()) {
            reply_err("MENU", "order");  /* before HELLO, no menu event could be sent */
            return;
        }
        menu = (uint8_t)on;
        cdc_menu_host(on);
        reply(on ? "OK MENU state=on" : "OK MENU state=off");
    } else if (value != 0 && *value != '\0') {
        if (!menu) {
            reply_err("MENU", "order");
        } else {
            reply(cdc_menu_value(value, board_millis()) ? "OK MENU" : "ERR MENU range");
        }
    } else {
        reply_err("MENU", "syntax");
    }
}

/* CSYNC FILTER n: TI1 input filter, which moves the CSYNC edge against the DAC clock. */
static void cmd_csync(const char *arg)
{
    const char *value = after(arg, "FILTER");
    const int32_t n = value != 0 ? number(value) : -1;
    if (n < 0) {
        reply_err("CSYNC", "syntax");
    } else if (n > 15) {
        reply_err("CSYNC", "range");
    } else {
        csync_set_filter((uint32_t)n);
        reply_end(put_u32(put_str(reply_buf, "OK CSYNC filter="), (uint32_t)n));
    }
}

static int hex_digit(char c)
{
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
        return c - 'a' + 10;
    }
    if (c >= 'A' && c <= 'F') {
        return c - 'A' + 10;
    }
    return -1;
}

/* SEND <1|2> <frame in hex>: a frame (checksum included) on the car (1) or the navigation
 * (2) I-Bus, for tests. */
static void ibus_send_frame(const char *arg)
{
    uint8_t frame[IBUS_MAX_FRAME];
    uint32_t len = 0;

    const uint32_t bus = arg[0] == '1' ? IBUS_CAR : arg[0] == '2' ? IBUS_NAV : 99u;
    if (bus == 99u || arg[1] != ' ') {
        reply_err("IBUS", "syntax");
        return;
    }
    for (const char *s = arg + 2; *s != '\0'; s += 2) {
        const int hi = hex_digit(s[0]);
        const int lo = hex_digit(s[1]);
        if (hi < 0 || lo < 0 || len >= sizeof frame) {
            reply_err("IBUS", "syntax");
            return;
        }
        frame[len++] = (uint8_t)((hi << 4) | lo);
    }
    uint8_t sum = 0;
    for (uint32_t i = 0; i < len; i++) {
        sum ^= frame[i];
    }
    if (len < 5u || frame[1] != len - 2u || sum != 0u) {
        reply_err("IBUS", "syntax");
    } else if (!ibus_send(bus, frame, len)) {
        reply_err("IBUS", "busy");
    } else {
        char *p = put_str(reply_buf, bus == IBUS_CAR ? "OK IBUS bus=1" : "OK IBUS bus=2");
        reply_end(put_str(p, ibus_lin_on() ? " lin=on" : " lin=off"));
    }
}

static void cmd_ibus(const char *arg)
{
    const char *value = after(arg, "MONITOR");
    if (value != 0 && (same(value, "ON") || same(value, "OFF"))) {
        monitor = (uint8_t)same(value, "ON");
        reply(monitor ? "OK IBUS monitor=on" : "OK IBUS monitor=off");
    } else if ((value = after(arg, "SEND")) != 0) {
        ibus_send_frame(value);
    } else {
        reply_err("IBUS", "syntax");
    }
}

static const struct {
    const char *name;
    void (*run)(const char *arg);
} commands[] = {
    { "HELLO", cmd_hello },     { "STATE", cmd_state },   { "PING", cmd_ping },
    { "VERSION", cmd_version }, { "DFU", cmd_dfu },       { "STATUS", cmd_status },
    { "DIAG", cmd_diag },       { "RGB", cmd_rgb },       { "PDC", cmd_pdc },
    { "TIME", cmd_time },       { "MENU", cmd_menu },     { "CSYNC", cmd_csync },
    { "IBUS", cmd_ibus },
};

static void command(const char *text)
{
    for (uint32_t i = 0; i < sizeof commands / sizeof commands[0]; i++) {
        const char *arg = after(text, commands[i].name);
        if (arg != 0) {
            commands[i].run(arg);
            return;
        }
    }
    /* ERR <the first word as sent> unknown */
    char *p = put_str(reply_buf, "ERR ");
    for (uint32_t n = 0; *text != '\0' && *text != ' ' && n < 16u; n++) {
        *p++ = *text++;
    }
    reply_end(p == reply_buf + 4 ? put_str(p, "LINE syntax") : put_str(p, " unknown"));
}

void host_poll(void)
{
    const uint8_t open = (uint8_t)usb_cdc_ready();
    const uint32_t session = usb_cdc_session();
    if ((port_open && !open) || session != port_session) {
        session_settings_off();
        events_stop();
        line_len = 0;
        line_bad = 0;
        rx_len = rx_pos = 0;
        reply_len = 0;
    }
    port_session = session;
    port_open = open;

    /* The board's own states, for the events. */
    events_rgb(hw_rgb() == RGB_RPI);
    events_pdc(pdc_state());
    events_changer(cdchanger_state(), cdchanger_playing());

    carclock_minute_t m;
    const int clock = carclock_poll(board_millis(), &m);
    if (clock != 0) {
        char out[48];
        char *p = put_str(out, clock > 0 ? "EVT CLOCK result=sent" : "EVT CLOCK result=busy");
        *put_minute(put_str(p, " at="), &m) = '\0';
        events_action(out);
    }

    if (reply_len != 0u) {
        if (!usb_cdc_write(reply_buf, reply_len)) {
            return;
        }
        reply_len = 0;
    }
    for (;;) {
        if (rx_pos == rx_len) {
            rx_len = usb_cdc_read(rx, sizeof rx, port_session);
            rx_pos = 0;
            if (rx_len == 0u) {
                break;
            }
        }
        const char c = (char)rx[rx_pos++];
        if (c == '\r' || c == '\n') {
            if (line_bad) {
                reply("ERR LINE syntax");
            } else if (line_len != 0u) {
                line[line_len] = '\0';
                command(line);
            }
            line_len = 0;
            line_bad = 0;
            if (reply_len != 0u) {
                return;  /* the next command waits for this reply */
            }
        } else if (c < ' ' || c > '~' || line_len == LINE_MAX - 1u) {
            line_bad = 1;
        } else {
            line[line_len++] = c;
        }
    }
    events_poll(write_line);
}
