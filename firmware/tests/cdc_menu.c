/* SPDX-License-Identifier: GPL-2.0-only */
#include "cdc_menu.h"
#include "cdchanger.h"
#include "config.h"
#include "ibus.h"
#include "lm.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static char screen[8][15], buffered[8][15], last_edit[64], last_request[64];
static int displays, edits, pi_shown, cm_on, nav_busy, usb_busy;
static int area_titles, indexed_titles, title_flushes;
static int strip_clears, legacy_strip_clears;
static char status[6], buffered_status[6];
static uint32_t now;
static vehicle_t car;

static int display(const uint8_t *f, uint32_t len)
{
    if (nav_busy) return 0;
    uint8_t checksum = 0;
    for (unsigned i = 0; i < len; i++) checksum ^= f[i];
    assert(!checksum && len == f[1] + 2u);
    assert(f[0] == 0x68 && f[2] == 0x3B);
    displays++;
    if (f[4] == 0x62) {
        if (f[3] == 0x23) {
            assert(len == 16 && f[5] == 0x30 && !memcmp(f + 6, "NavBridge", 9));
            area_titles++;
        } else if (f[3] == 0x21) {
            assert(len == 17 && f[5] == 1 && f[6] == 0x40 && !memcmp(f + 7, "NavBridge", 9));
            indexed_titles++;
        } else if (f[3] == 0xA5 && f[6] == 1) {
            assert(len == 13 && f[5] == 1);
            memcpy(buffered_status, f + 7, 5);
        } else if (f[3] == 0xA5 && f[6] == 0x49) {
            assert(len == 28 && f[5] == 1 && !memcmp(f + 7, "                    ", 20));
            legacy_strip_clears++;
        } else {
            assert(f[3] == 0xA5 && len == 8 && f[5] == 1 && f[6] == 0);
            memcpy(status, buffered_status, sizeof status);
            title_flushes++;
        }
        return 1;
    }
    assert(f[4] == 0x61);
    if (f[3] == 0xA5) {
        assert(len == 8 && f[5] == 1 && f[6] == 0);
        memcpy(screen, buffered, sizeof screen);
    } else {
        assert(f[3] == 0x21 && f[5] == 0);
        if (f[6] == 0x20) {
            memset(buffered, 0, sizeof buffered);
            memset(screen, 0, sizeof screen);
            return 1;
        }
        if (f[6] == 9) {
            assert(len == 10 && f[7] == 6 && f[8] == 6);
            strip_clears++;
            return 1;
        }
        unsigned row = f[6] & 7u;
        assert((f[6] & ~0x47u) == 0 && len >= 23);
        memcpy(buffered[row], f + 7, 14);
        for (int i = 13; i >= 0 && buffered[row][i] == ' '; i--) buffered[row][i] = 0;
        for (unsigned i = 21; i < len - 1; i++) {
            assert(f[i] == 6);
            if (i > 21) {
                assert(row < 7);
                buffered[++row][0] = 0;
            }
        }
    }
    return 1;
}

static int event(const char *s)
{
    if (usb_busy) return 0;
    if (!strncmp(s, "EVT MENU_GET ", 13)) {
        strcpy(last_request, s);
    } else {
        edits++;
        strcpy(last_edit, s);
    }
    return 1;
}

static void show_pi(void) { pi_shown = 1; }
static int changer_send(const uint8_t *f, uint32_t len)
{
    assert(f[0] == 0x18 && len == f[1] + 2u);
    return 1;
}

static void poll_menu(void)
{
    for (int i = 0; i < 12; i++) {
        cdc_menu_source(pi_shown, cm_on);
        cdc_menu_poll(now++);
    }
}

static int frame(unsigned bus, uint8_t src, uint8_t dst, const uint8_t *data, unsigned n)
{
    uint8_t f[IBUS_MAX_FRAME] = { src, (uint8_t)(n + 2u), dst };
    assert(n + 4u <= sizeof f);
    memcpy(f + 3, data, n);
    for (unsigned i = 0; i < n + 3u; i++) f[n + 3u] ^= f[i];
    cdc_menu_source(pi_shown, cm_on);
    int local = cdc_menu_frame(bus, f, n + 4u, now);
    cdchanger_frame(f, n + 4u, now);
    return local;
}

static void playback(uint8_t command)
{
    const uint8_t data[] = { 0x38, command, 0 };
    assert(!frame(IBUS_CAR, 0x68, 0x18, data, sizeof data));
    poll_menu();
}

static int selection(unsigned bus, unsigned code)
{
    const uint8_t data[] = { 0x31, 0x61, 0, (uint8_t)code };
    return frame(bus, 0x3B, 0x68, data, sizeof data);
}

static void click(unsigned row)
{
    assert(selection(IBUS_NAV, row));
    assert(selection(IBUS_NAV, 0x40 | row));
    poll_menu();
}

static void root(void)
{
    static const char *names[] = { "NavBridge", "Settings", "Audio", "Video", "GNSS", "System", "IBUS" };
    for (unsigned i = 0; i < 7; i++) assert(!strcmp(screen[i], names[i]));
    assert(!screen[7][0]);
}

static void enter(unsigned slot)
{
    int before = strip_clears;
    click(slot);
    assert(strip_clears == before + 1);
}

static void cycle(unsigned slot, const char *expected)
{
    int before = edits, clears = strip_clears;
    assert(selection(IBUS_NAV, slot) && edits == before);
    assert(selection(IBUS_NAV, 0x40 | slot));
    poll_menu();
    assert(edits == before + 1 && !strcmp(last_edit, expected));
    assert(strip_clears == clears && !strcmp(screen[3], "Back"));
}

static void back(void)
{
    assert(!screen[2][0] && !strcmp(screen[3], "Back") && !screen[7][0]);
    click(3);
}

static void rows(const char *left, const char *left2, const char *right, const char *right2)
{
    assert(!strcmp(screen[0], left) && !strcmp(screen[1], left2));
    assert(!strcmp(screen[4], right) && !strcmp(screen[5], right2));
}

/* A frame from the car, as main.c hands it to the readings and to the light module's. */
static void heard(uint8_t src, uint8_t dst, const uint8_t *data, unsigned n)
{
    uint8_t f[IBUS_MAX_FRAME] = { src, (uint8_t)(n + 2u), dst };
    memcpy(f + 3, data, n);
    for (unsigned i = 0; i < n + 3u; i++) f[n + 3u] ^= f[i];
    vehicle_frame(&car, f, n + 4u);
    lm_frame(f, n + 4u, now);
}
#define HEARD(src, dst, ...) \
    heard(src, dst, (const uint8_t[]){ __VA_ARGS__ }, sizeof((const uint8_t[]){ __VA_ARGS__ }))

static char asked[8];  /* what was asked of the light module, in order: I, its identity; S */
static int lm_refused;
static int lm_send(const uint8_t *f, uint32_t len)
{
    static const uint8_t identity[] = { 0x3F, 3, 0xD0, 0x00, 0xEC }, state[] = { 0x3F, 3, 0xD0, 0x0B, 0xE7 };
    assert(len == 5 && strlen(asked) < sizeof asked - 1u);
    if (lm_refused) return 0;
    if (!memcmp(f, identity, 5)) strcat(asked, "I");
    else assert(!memcmp(f, state, 5)), strcat(asked, "S");
    return 1;
}

static void lm_identity(uint8_t index)
{
    uint8_t d[13] = { 0xA0 };  /* D0 0F 3F A0 ... */
    d[7] = index;
    heard(0xD0, 0x3F, d, sizeof d);
}

static void lm_status(uint8_t battery, unsigned oil)
{
    uint8_t d[33] = { 0xA0 };  /* D0 23 3F A0 ... */
    d[10] = battery;
    d[20] = (uint8_t)(oil % 255u);
    d[21] = (uint8_t)(oil / 255u);
    heard(0xD0, 0x3F, d, sizeof d);
}

static void wait_ms(unsigned ms)
{
    now += ms;
    lm_poll(now);
    poll_menu();
}

static void answers(const char *battery, const char *oil)
{
    poll_menu();
    rows(battery, oil, "", "");
}

/* Battery and oil temperature: asked for by a press, never before. */
static void request_page(int pi)
{
    lm_init(lm_send);
    asked[0] = 0;
    enter(5);
    wait_ms(10000);
    answers("Battery", "Oil temp");
    lm_status(170, 1000);  /* somebody else's answer */
    answers("Battery", "Oil temp");
    assert(!asked[0]);

    click(0);
    answers("Battery ...", "Oil temp");
    assert(!strcmp(asked, "I"));
    lm_status(170, 1000);  /* not the answer to the identity */
    answers("Battery ...", "Oil temp");
    lm_identity(0x12);
    assert(!strcmp(asked, "IS"));
    lm_identity(0x12);
    lm_status(170, 1000);
    answers("Battery 12.5 V", "Oil temp");
    wait_ms(10000);
    answers("Battery 12.5 V", "Oil temp");
    assert(!strcmp(asked, "IS"));  /* once a press */

    click(1);  /* the identity is known */
    answers("Battery 12.5 V", "Oil temp ...");
    click(0);  /* joins the same request */
    answers("Battery ...", "Oil temp ...");
    assert(!strcmp(asked, "ISS"));
    lm_status(190, 1000);
    answers("Battery 13.9 V", "Oil temp 109 C");
    asked[0] = 0;
    click(1);
    lm_status(190, 1200);
    answers("Battery 13.9 V", "Oil temp 121 C");
    click(1);
    lm_status(190, 0);  /* no sensor */
    answers("Battery 13.9 V", "Oil temp --");

    click(0);  /* no answer */
    wait_ms(LM_TIMEOUT_MS / 2);
    answers("Battery ...", "Oil temp --");
    wait_ms(LM_TIMEOUT_MS);
    answers("Battery --", "Oil temp --");
    lm_status(170, 1000);  /* too late */
    answers("Battery --", "Oil temp --");

    click(0);
    lm_status(170, 1000);
    answers("Battery 12.5 V", "Oil temp --");
    cdc_menu_host(!pi);  /* the Pi going away or coming back changes nothing here */
    answers("Battery 12.5 V", "Oil temp --");
    cdc_menu_host(pi);
    answers("Battery 12.5 V", "Oil temp --");
    back();
    enter(5);
    answers("Battery", "Oil temp");  /* a new visit, a new press */
    click(0);
    back();  /* left before the answer */
    lm_status(170, 1000);
    enter(5);
    answers("Battery", "Oil temp");

    static const struct { uint8_t index; unsigned oil; const char *text; } modules[] = {
        { 0x14, 46, "Oil temp 101 C" },  /* the last LCM */
        { 0x13, 250, "Oil temp 15 C" },
        { 0x13, 190, "Oil temp -3 C" },
        { 0x13, 20, "Oil temp --" },     /* out of range */
        { 0x30, 1000, "Oil temp --" },   /* E46 or Z4 */
        { 0x05, 1000, "Oil temp --" },
    };
    for (unsigned i = 0; i < sizeof modules / sizeof modules[0]; i++) {
        lm_init(lm_send);
        asked[0] = 0;
        click(1);
        lm_identity(modules[i].index);
        lm_status(170, modules[i].oil);
        poll_menu();
        assert(!strcmp(screen[1], modules[i].text));
    }

    lm_init(lm_send);  /* a module that gives no identity still gives the battery */
    asked[0] = 0;
    click(0);
    click(1);
    wait_ms(LM_TIMEOUT_MS);
    assert(!strcmp(asked, "IS"));
    lm_status(255, 1000);
    answers("Battery 18.7 V", "Oil temp --");

    lm_init(lm_send);  /* the E38's first module */
    asked[0] = 0;
    click(0);
    lm_identity(0x05);
    HEARD(0xD0, 0x3F, 0xA0);  /* only an acknowledgement */
    answers("Battery ...", "Oil temp --");
    uint8_t e38[23] = { 0xA0 };  /* D0 19 3F A0 ... */
    e38[7] = 163;
    heard(0xD0, 0x3F, e38, sizeof e38);
    answers("Battery 11.9 V", "Oil temp --");

    lm_refused = 1;  /* the bus's queue is full: as if nothing answered */
    click(0);
    answers("Battery ...", "Oil temp --");
    wait_ms(LM_TIMEOUT_MS);
    answers("Battery --", "Oil temp --");
    lm_refused = 0;
    back();
}

/* The car's pages, from the main menu. The same with and without the Pi. */
static void ibus_pages(int pi)
{
    root();
    last_request[0] = 0;
    enter(6);
    rows("Car", "Engine", "Warnings", "Request");
    assert(!screen[6][0]);

    enter(0);
    rows("Speed --", "Outside --", "Handbrake --", "Lights --");
    HEARD(0x80, 0xBF, 0x11, 0x03);
    HEARD(0x80, 0xBF, 0x18, 125, 8);
    HEARD(0x80, 0xBF, 0x19, 0xF4, 0xE2, 0);
    HEARD(0x80, 0xBF, 0x13, 0x00, 0x00, 0x00);
    HEARD(0xD0, 0xBF, 0x5B, 0x01, 0, 0, 0);
    wait_ms(1000);
    rows("Speed 250 km/h", "Outside -12 C", "Handbrake Off", "Lights Parking");
    int before = displays;
    HEARD(0x80, 0xBF, 0x18, 1, 65);
    poll_menu();
    assert(displays == before);  /* at most once a second */
    wait_ms(1000);
    assert(!strcmp(screen[0], "Speed 2 km/h") && displays == before + 2);  /* its row, and the flush */
    before = displays;
    wait_ms(7000);  /* no expiry: they are the last the car said */
    assert(displays == before && !strcmp(screen[1], "Outside -12 C"));
    HEARD(0x80, 0xBF, 0x18, 0xFF, 65);  /* no valid speed */
    HEARD(0x80, 0xBF, 0x13, 0x01, 0x00, 0x00);
    HEARD(0xD0, 0xBF, 0x5B, 0x03, 0, 0, 0);
    wait_ms(1000);
    rows("Speed --", "Outside -12 C", "Handbrake On", "Lights Low");
    HEARD(0xD0, 0xBF, 0x5B, 0x07, 0, 0, 0);
    wait_ms(1000);
    assert(!strcmp(screen[5], "Lights High"));
    HEARD(0xD0, 0xBF, 0x5B, 0x00, 0, 0, 0);
    wait_ms(1000);
    assert(!strcmp(screen[5], "Lights Off"));
    back();

    enter(1);
    rows("RPM 6500", "Coolant -30 C", "Avg --", "Range --");
    HEARD(0x80, 0xE7, 0x24, 0x04, 0, '1', '2', '.', '3', ' ', 'L', '/', '1', '0', '0');
    HEARD(0x80, 0xE7, 0x24, 0x06, 0, '1', '2', '3', '4', ' ', 'K', 'M');
    wait_ms(1000);
    rows("RPM 6500", "Coolant -30 C", "Avg 12.3 L/100", "Range 1234 km");
    before = edits;
    for (unsigned slot = 0; slot < 6; slot += slot == 1 ? 3 : 1) click(slot);
    assert(edits == before && !strcmp(screen[0], "RPM 6500"));
    back();

    enter(4);
    rows("Oil press OK", "Oil level --", "Engine --", "Gearbox OK");  /* the short frame */
    HEARD(0x80, 0xBF, 0x13, 0x12, 0x00, 0x00, 0x02, 0x00, 0x01, 0x40);
    wait_ms(1000);
    rows("Oil press Low", "Oil level Low", "Engine Fault", "Gearbox Fault");
    /* Brake pads, hot coolant and DSC off are not shown; 0x04 is the diesel's injection. */
    HEARD(0x80, 0xBF, 0x13, 0x04, 0x00, 0x00, 0x20, 0x00, 0x08, 0x40);
    wait_ms(1000);
    rows("Oil press OK", "Oil level OK", "Engine OK", "Gearbox OK");
    HEARD(0x80, 0xBF, 0x13, 0x00, 0x00, 0x00, 0x04, 0x00, 0x00, 0x40);
    wait_ms(1000);
    rows("Oil press OK", "Oil level OK", "Engine Fault", "Gearbox OK");
    HEARD(0x80, 0xBF, 0x13, 0x00, 0x00, 0x00, 0x00, 0x00, 0x80, 0x40);  /* no valid data */
    wait_ms(1000);
    rows("Oil press OK", "Oil level --", "Engine --", "Gearbox OK");
    HEARD(0x80, 0xBF, 0x11, 0x01);  /* ignition off: nothing to tell any more */
    wait_ms(1000);
    rows("Oil press --", "Oil level --", "Engine --", "Gearbox --");
    back();
    enter(1);
    rows("RPM --", "Coolant -30 C", "Avg 12.3 L/100", "Range 1234 km");
    back();
    enter(0);
    rows("Speed --", "Outside -12 C", "Handbrake Off", "Lights Off");
    back();
    request_page(pi);
    back();
    assert(!last_request[0]);  /* nothing asked of the Pi */
    root();
    vehicle_init(&car);
}

static void volume_menu(unsigned slot, const char *up, const char *down, const char *level)
{
    int before = edits;
    enter(slot);
    assert(!strcmp(screen[0], up) && !strcmp(screen[1], down));
    assert(!screen[2][0] && !strcmp(screen[3], "Back"));
    assert(!screen[4][0] && !screen[5][0] && !screen[6][0]);
    assert(!strcmp(screen[7], level) && !strcmp(last_request, "EVT MENU_GET section=AUDIO"));
    click(7);
    assert(edits == before && !strcmp(screen[0], up));  /* current level is read-only */
}

int main(void)
{
    cm_on = 1;
    cdchanger_init(changer_send);
    vehicle_init(&car);
    cdc_menu_init(display, event, show_pi, &car);
    const uint8_t poll[] = { 0x01 };
    assert(!frame(IBUS_CAR, 0x68, 0x18, poll, sizeof poll));
    cdchanger_poll(now += CDCHANGER_ANSWER_MS);
    playback(0);  /* a poll or status request alone does not open the menu */
    assert(displays == 0 && !selection(IBUS_NAV, 0x40));
    nav_busy = 1;
    playback(3);
    assert(selection(IBUS_NAV, 0x40) && !pi_shown);
    nav_busy = 0;
    poll_menu();
    root();
    assert(area_titles == 1 && !strcmp(status, "Wait "));
    const uint8_t track[] = { 0x23, 0x40, 0x20, 7, ' ', 8, 'T', 'R', ' ', '0', '1' };
    assert(!frame(IBUS_CAR, 0x68, 0xFF, track, sizeof track));
    poll_menu();
    assert(area_titles == 2);
    const uint8_t station[] = { 0x23, 0x40, 0x20, 'F', 'M' };
    assert(!frame(IBUS_CAR, 0x68, 0x3B, station, sizeof station));
    assert(!frame(IBUS_CAR, 0x68, 0x80, track, sizeof track));
    poll_menu();
    assert(area_titles == 2);

    cm_on = 0;
    poll_menu();
    root();
    assert(!strcmp(status, "Off  "));
    enter(0);  /* the NavBridge page */
    assert(!strcmp(screen[0], "AA - CarPlay") && !strcmp(screen[1], "Wireless"));
    assert(!strcmp(screen[4], "Pair phone") && !strcmp(screen[5], "Paired phones"));
    click(0);
    assert(!pi_shown);  /* the Pi is off */
    back();
    cm_on = 1;
    poll_menu();
    assert(!strcmp(status, "Wait "));
    cdc_menu_host(1);
    poll_menu();
    assert(!strcmp(status, "Ready"));
    cdc_menu_host(0);
    poll_menu();
    assert(!strcmp(status, "Wait "));
    assert(!selection(IBUS_CAR, 0x40));
    assert(selection(IBUS_NAV, 0) && !pi_shown);

    const int legacy_before = legacy_strip_clears;
    enter(1);
    assert(legacy_strip_clears == legacy_before + 1);
    assert(!strcmp(screen[4], "Autoswitch --") && !strcmp(screen[5], "GNSS rate --"));
    assert(!screen[7][0] && !strcmp(status, "Wait "));
    click(2);  /* spacer above Back */
    click(7);  /* former status slot */
    assert(!strcmp(screen[0], "Reverse --") && !strcmp(screen[3], "Back") && !edits);
    click(0);
    assert(!strcmp(screen[0], "Reverse --") && !strcmp(screen[1], "Body --"));
    assert(!edits && !cdc_menu_value("REVERSE PDC", now));
    cdc_menu_host(1);
    poll_menu();
    assert(!strcmp(status, "Ready") && !screen[7][0]);
    assert(!strcmp(last_request, "EVT MENU_GET section=SETTINGS"));
    click(0);
    assert(!edits);  /* nothing from the app yet */
    assert(cdc_menu_value("REVERSE None", now));
    cycle(0, "EVT MENU_SET key=REVERSE value=Next");
    cycle(0, "EVT MENU_SET key=REVERSE value=Next");  /* a burst: the app steps once for each */
    assert(cdc_menu_value("REVERSE Mirror", now));  /* any of the app's choices */
    poll_menu();
    assert(!strcmp(screen[0], "Reverse Mirror"));
    assert(cdc_menu_value("AUTO_SWITCH Off", now));
    poll_menu();
    assert(!strcmp(screen[4], "Autoswitch Off"));  /* the full 14 characters */
    cycle(4, "EVT MENU_SET key=AUTO_SWITCH value=On");
    cycle(4, "EVT MENU_SET key=AUTO_SWITCH value=Off");
    assert(cdc_menu_value("GNSS_RATE 1Hz", now));
    poll_menu();
    assert(!strcmp(screen[5], "GNSS rate 1Hz"));
    cycle(5, "EVT MENU_SET key=GNSS_RATE value=Next");
    assert(cdc_menu_value("GNSS_RATE 10Hz", now));
    poll_menu();
    assert(!strcmp(screen[5], "GNSS rate 10Hz"));
    assert(cdc_menu_value("BODY_TYPE E85", now));
    poll_menu();
    assert(!strcmp(screen[1], "Body E85"));
    cycle(1, "EVT MENU_SET key=BODY_TYPE value=Next");
    assert(cdc_menu_value("BODY_TYPE Default", now));
    poll_menu();
    assert(!strcmp(screen[1], "Body Default"));
    assert(cdc_menu_value("BODY_TYPE -", now));
    int unavailable_edits = edits;
    click(1);
    assert(edits == unavailable_edits && !strcmp(screen[1], "Body --"));
    back();
    root();

    enter(2);
    assert(!strcmp(last_request, "EVT MENU_GET section=AUDIO"));
    assert(!strcmp(screen[0], "Speakers --") && !strcmp(screen[1], "Mic --") && !strcmp(screen[4], "Calls --"));
    volume_menu(0, "+10%", "-10%", "--");
    int before = edits;
    click(0);
    assert(edits == before);
    assert(cdc_menu_value("SPEAKERS 75%", now));
    cycle(0, "EVT MENU_SET key=SPEAKERS value=85%");
    cycle(0, "EVT MENU_SET key=SPEAKERS value=95%");
    assert(cdc_menu_value("SPEAKERS 85%", now));  /* earlier confirmation mid-burst */
    cycle(0, "EVT MENU_SET key=SPEAKERS value=100%");
    before = edits;
    click(0);
    assert(edits == before && !strcmp(screen[7], "85%"));
    cycle(1, "EVT MENU_SET key=SPEAKERS value=90%");
    assert(cdc_menu_value("SPEAKERS 90%", now));
    click(3);
    assert(!strcmp(screen[0], "Speakers 90%") && !screen[7][0]);
    assert(cdc_menu_value("MIC 7%", now));
    volume_menu(1, "+10%", "-10%", "7%");
    cycle(1, "EVT MENU_SET key=MIC value=0%");
    before = edits;
    click(1);
    assert(edits == before);
    cycle(0, "EVT MENU_SET key=MIC value=10%");
    assert(cdc_menu_value("MIC Muted", now));  /* display-only readback */
    before = edits;
    click(0);
    assert(edits == before && !strcmp(screen[7], "Muted"));
    click(3);
    assert(cdc_menu_value("CALLS -2 dB", now));
    volume_menu(4, "+1 dB", "-1 dB", "-2 dB");
    cycle(1, "EVT MENU_SET key=CALLS value=0 dB");
    for (unsigned level = 1; level <= 10; level++) {
        char command[64];
        snprintf(command, sizeof command, "EVT MENU_SET key=CALLS value=+%u dB", level);
        cycle(0, command);
    }
    assert(cdc_menu_value("CALLS +10 dB", now));
    before = edits;
    usb_busy = 1;
    click(1);
    assert(edits == before && !strcmp(screen[6], "USB busy") && !strcmp(screen[7], "+10 dB"));
    usb_busy = 0;
    cycle(1, "EVT MENU_SET key=CALLS value=+9 dB");
    assert(!screen[6][0]);
    usb_busy = 1;
    click(1);
    usb_busy = 0;
    poll_menu();
    assert(!strcmp(screen[6], "USB busy"));  /* still shown just after the USB recovers */
    now += 2100;
    poll_menu();
    assert(!screen[6][0]);  /* gone once a value request goes out */
    assert(cdc_menu_value("CALLS +4 dB", now));
    cycle(1, "EVT MENU_SET key=CALLS value=+3 dB");
    now += 7000;
    before = edits;
    click(0);
    assert(edits == before && !strcmp(screen[7], "--"));
    cdc_menu_host(0);
    click(0);
    assert(edits == before && !strcmp(status, "Wait "));
    cdc_menu_host(1);
    click(3);
    assert(!strcmp(screen[4], "Calls --") && !screen[7][0]);
    back();
    enter(3);
    assert(!strcmp(last_request, "EVT MENU_GET section=VIDEO"));
    assert(!strcmp(screen[4], "Display --"));
    assert(!cdc_menu_value("DPI 160", now));  /* its key before UI_SIZE */
    assert(cdc_menu_value("UI_SIZE Normal", now));
    cycle(0, "EVT MENU_SET key=UI_SIZE value=Next");
    assert(!strcmp(screen[0], "UI size Normal"));  /* the full 14 characters */
    assert(cdc_menu_value("CODEC H264", now));
    usb_busy = 1;
    before = edits;
    click(1);
    click(6);  /* feedback on the section page is not a setting */
    assert(edits == before && !strcmp(screen[6], "USB busy"));
    usb_busy = 0;
    cycle(1, "EVT MENU_SET key=CODEC value=Next");
    assert(!screen[6][0]);
    assert(cdc_menu_value("CODEC H265", now));
    poll_menu();
    assert(!strcmp(screen[1], "Codec H265"));
    assert(cdc_menu_value("FORMAT 4:3", now));
    poll_menu();
    assert(!strcmp(screen[4], "Display 4:3"));
    cycle(4, "EVT MENU_SET key=FORMAT value=16:9");
    cycle(4, "EVT MENU_SET key=FORMAT value=4:3");
    before = edits;
    click(5);  /* nothing to step from until the app sends its theme */
    assert(edits == before && !strcmp(screen[5], "Theme --"));
    assert(cdc_menu_value("THEME Amber", now));
    poll_menu();
    assert(!strcmp(screen[5], "Theme Amber"));
    cycle(5, "EVT MENU_SET key=THEME value=Next");
    assert(cdc_menu_value("THEME Burgundy", now));  /* any name of the app's */
    poll_menu();
    assert(!strcmp(screen[5], "Theme Burgundy"));  /* the full 14 characters */
    now += 7000;
    before = edits;
    click(1);
    click(5);
    assert(edits == before && !strcmp(screen[1], "Codec --") && !strcmp(screen[5], "Theme --"));
    back();

    click(4);
    assert(!strcmp(last_request, "EVT MENU_GET section=GNSS"));
    assert(!cdc_menu_value("LAT 1\x06", now));
    assert(!cdc_menu_value("LAT 123456789012345", now));
    assert(cdc_menu_value("LAT 48.8566", now));
    poll_menu();
    assert(!strcmp(screen[4], "Lat 48.8566"));
    before = displays;
    assert(cdc_menu_value("LAT 48.8566", now));
    poll_menu();
    assert(displays == before);
    now += 7000;
    poll_menu();
    assert(!strcmp(screen[4], "Lat --"));
    back();
    click(5);
    assert(!strcmp(last_request, "EVT MENU_GET section=SYSTEM"));
    assert(cdc_menu_value("MODEL CM4", now));
    poll_menu();
    assert(!strcmp(screen[0], "Pi CM4"));
    assert(!screen[6][0]);
    cdc_menu_host(0);
    poll_menu();
    assert(!strcmp(screen[0], "Pi --") && !screen[7][0] && !strcmp(status, "Wait "));
    back();
    ibus_pages(0);
    cdc_menu_host(1);
    poll_menu();
    ibus_pages(1);
    enter(0);
    assert(!strcmp(last_request, "EVT MENU_GET section=PHONES"));
    cycle(4, "EVT MENU_SET key=PAIRING value=On");
    assert(cdc_menu_value("PAIRING 120", now));
    poll_menu();
    assert(!strcmp(screen[4], "Pair phone 120"));
    cycle(4, "EVT MENU_SET key=PAIRING value=Off");  /* stops pairing */
    assert(cdc_menu_value("PAIRING -", now));
    poll_menu();
    assert(!strcmp(screen[4], "Pair phone"));
    enter(5);  /* Paired phones */
    assert(!strcmp(screen[0], "--") && !strcmp(screen[5], "--") && !screen[2][0]);
    before = edits;
    int clears = strip_clears;
    click(0);  /* no phone there */
    assert(edits == before && strip_clears == clears && !strcmp(screen[0], "--"));
    assert(cdc_menu_value("PHONE1 Pixel 8", now) && cdc_menu_value("PHONE2 iPhone 15 Pro", now));
    poll_menu();
    assert(!strcmp(screen[0], "Pixel 8") && !strcmp(screen[1], "iPhone 15 Pro"));
    enter(1);  /* the iPhone's page */
    assert(!strcmp(last_request, "EVT MENU_GET section=PHONES"));
    assert(!strcmp(screen[0], "Disconnect") && !strcmp(screen[1], "Forget"));
    assert(!screen[4][0] && !screen[5][0]);  /* no name */
    assert(cdc_menu_value("PHONE2 iPhone 15", now));
    poll_menu();
    assert(!screen[4][0]);
    before = edits;
    enter(0);  /* Disconnect, then back to the list */
    assert(edits == before + 1 && !strcmp(last_edit, "EVT MENU_SET key=PHONE2 value=Disconnect"));
    assert(!strcmp(screen[0], "Pixel 8") && !strcmp(screen[1], "iPhone 15"));
    enter(0);  /* the Pixel's page */
    assert(!strcmp(screen[0], "Disconnect") && !screen[4][0]);
    back();  /* to the list, nothing sent */
    assert(edits == before + 1 && !strcmp(screen[0], "Pixel 8"));
    enter(0);
    enter(1);  /* Forget */
    assert(edits == before + 2 && !strcmp(last_edit, "EVT MENU_SET key=PHONE1 value=Forget"));
    assert(cdc_menu_value("PHONE1 -", now));
    poll_menu();
    assert(!strcmp(screen[0], "--"));
    back();  /* to the NavBridge page */
    assert(!strcmp(screen[0], "AA - CarPlay"));
    enter(1);  /* Wireless */
    assert(!strcmp(last_request, "EVT MENU_GET section=WIRELESS"));
    assert(!strcmp(screen[0], "Enable --") && !strcmp(screen[1], "Password --"));
    before = edits;
    click(1);  /* no password yet */
    assert(!strcmp(screen[1], "Password --"));
    assert(cdc_menu_value("WIRELESS Off", now) && cdc_menu_value("PASSWORD x7 Kq9!mP2", now));
    poll_menu();
    assert(!strcmp(screen[0], "Enable Off") && !strcmp(screen[1], "Password ****"));
    click(1);
    assert(!strcmp(screen[1], "x7 Kq9!mP2"));
    click(1);
    assert(!strcmp(screen[1], "Password ****") && edits == before);  /* the app is not told */
    cycle(0, "EVT MENU_SET key=WIRELESS value=On");
    click(1);
    back();
    enter(1);
    assert(!strcmp(screen[1], "Password ****"));  /* hidden again on leaving the page */
    back();
    usb_busy = 1;
    click(0);
    assert(pi_shown);
    usb_busy = 0;
    poll_menu();
    assert(!strcmp(last_edit, "EVT MENU_OPEN"));
    assert(!selection(IBUS_NAV, 0x41));
    pi_shown = 0;
    poll_menu();
    root();

    const uint8_t discs[] = { 0x21, 0x60, 0, 0x40, '1' };
    const uint8_t background[] = { 0x45, 0x91 }, foreground[] = { 0x45, 0x10 };
    assert(frame(IBUS_CAR, 0x68, 0x3B, discs, sizeof discs));
    assert(!frame(IBUS_NAV, 0x3B, 0x68, background, sizeof background));
    assert(!selection(IBUS_NAV, 0x40));
    assert(!frame(IBUS_CAR, 0x68, 0x3B, discs, sizeof discs));
    before = displays;
    playback(2);
    playback(3);
    assert(displays == before);  /* audio resumes behind the BMW menu */
    int flushes = title_flushes;
    assert(!frame(IBUS_NAV, 0x3B, 0x68, foreground, sizeof foreground));
    poll_menu();
    root();
    assert(indexed_titles == 1 && title_flushes == flushes + 1 && !strcmp(status, "Ready"));
    const uint8_t title_field[] = { 0xA5, 0x62, 1, 0, 'T', 'R', ' ', '0', '1' };
    const uint8_t two_fields[] = { 0x21, 0x62, 1, 0x40, 'T', 'R', ' ', '0', '1', 6, 'C', 'D' };
    const uint8_t other_field[] = { 0xA5, 0x62, 1, 2, 'C', 'D' };
    const uint8_t cd1[] = { 0xA5, 0x62, 1, 1, 'C', 'D', '1' };
    assert(frame(IBUS_CAR, 0x68, 0x3B, cd1, sizeof cd1));
    assert(frame(IBUS_CAR, 0x68, 0x3B, title_field, sizeof title_field));
    assert(!frame(IBUS_CAR, 0x68, 0x3B, other_field, sizeof other_field));
    assert(!frame(IBUS_CAR, 0x68, 0x3B, two_fields, sizeof two_fields));
    cdc_menu_poll(now++);
    assert(indexed_titles == 2 && title_flushes == flushes + 1);
    nav_busy = 1;
    cdc_menu_host(0);
    poll_menu();
    nav_busy = 0;
    poll_menu();
    assert(title_flushes == flushes + 2 && !strcmp(status, "Wait "));
    const uint8_t clear_header[] = { 0x21, 0x62, 1, 0x20 };
    assert(!frame(IBUS_CAR, 0x68, 0x3B, clear_header, sizeof clear_header));
    strcpy(buffered_status, "CD1  ");
    poll_menu();
    assert(!strcmp(status, "Wait "));
    const uint8_t disc_broadcast[] = { 0x23, 0x40, 0x20, 7, 'C', 'D', ' ', '1' };
    assert(!frame(IBUS_CAR, 0x68, 0xFF, disc_broadcast, sizeof disc_broadcast));
    strcpy(buffered_status, "CD 1 ");
    poll_menu();
    assert(!strcmp(status, "Wait "));
    /* Each submenu paints the persistent header even if the GT cleared it. */
    for (unsigned slot = 1; slot <= 5; slot++) {
        strcpy(buffered_status, "CD1  ");
        int legacy_clears = legacy_strip_clears;
        enter(slot);
        assert(legacy_strip_clears == legacy_clears);
        assert(!strcmp(status, "Wait ") && !screen[7][0]);
        back();
    }
    const uint8_t tone[] = { 0x37, 0x90 }, close_tone[] = { 0x46, 8 };
    frame(IBUS_CAR, 0x68, 0x3B, tone, sizeof tone);
    assert(!selection(IBUS_NAV, 0x40));
    before = displays;
    assert(!frame(IBUS_CAR, 0x68, 0x3B, title_field, sizeof title_field));
    assert(!frame(IBUS_CAR, 0x68, 0x3B, cd1, sizeof cd1));
    assert(!frame(IBUS_CAR, 0x68, 0xFF, track, sizeof track));
    poll_menu();
    assert(displays == before);
    frame(IBUS_CAR, 0x68, 0x3B, close_tone, sizeof close_tone);
    poll_menu();
    root();
    const uint8_t am[] = { 0x48, 0x21 };  /* the screen is the radio's, as without the menu */
    before = displays;
    assert(!frame(IBUS_CAR, 0xF0, 0x68, am, sizeof am));
    poll_menu();
    assert(displays == before && !selection(IBUS_NAV, 7));
    playback(3);  /* still in CD mode, or back in it */
    root();
    assert(selection(IBUS_NAV, 7));
    playback(1);
    assert(!screen[0][0] && !selection(IBUS_NAV, 0x40));
    playback(3);
    /* The radio can keep playing after key-off. It owns playback and the menu. */
    const uint8_t key_off[] = { 0x11, 0 };
    assert(!frame(IBUS_CAR, 0x80, 0xBF, key_off, sizeof key_off));
    poll_menu();
    assert(cdchanger_playing() && selection(IBUS_NAV, 0));
    const uint8_t real[] = { 2, 1 };
    frame(IBUS_CAR, 0x18, 0xFF, real, sizeof real);
    before = displays;
    playback(3);
    assert(cdchanger_state() == CDCHANGER_REAL && displays == before && !selection(IBUS_NAV, 0x40));
    puts("CDC menu tests passed");
    return 0;
}
