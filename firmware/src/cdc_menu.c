/* SPDX-License-Identifier: GPL-2.0-only
 *
 * The GT (navigation computer) draws this radio index and handles the rotary knob.
 * Only its selection messages come back here. All Pi-owned values are session data.
 * The car's own readings, under IBUS, come from the I-Bus: they need no Pi. Those under
 * Request are only asked for when their row is pressed (lm.h).
 */
#include "cdc_menu.h"
#include "cdchanger.h"
#include "ibus.h"
#include "ibus_msg.h"
#include "lm.h"
#include "put.h"
#include <stdlib.h>
#include <string.h>

#define GT 0x3Bu
#define CDC 0x18u
#define INDEX_LAYOUT 0x61u
#define HEADER_LAYOUT 0x62u
#define DISC_FIELD 1u  /* factory CD1 header zone, five characters */
#define MENU_TITLE_FIELD 9u  /* TMC selection title, separate from the NavBridge header */
#define ROW_WIDTH 14u  /* fits the older MK3 radio index */
#define INDEX_ROWS 8u
#define REQUEST_MS 2000u
#define EXPIRY_MS 6500u
#define CAR_REFRESH_MS 1000u  /* the car's readings: the RPM changes with every frame */

enum page {
    ROOT, SETTINGS, AUDIO, VIDEO, GNSS, SYSTEM, IBUS, NAVBRIDGE, PHONES, WIRELESS, PHONE, VOLUME,
    CAR, ENGINE, WARNINGS, REQUEST
};
/* Where Back goes: the root, unless listed. */
static const enum page parent[] = {
    [PHONES] = NAVBRIDGE, [WIRELESS] = NAVBRIDGE, [PHONE] = PHONES, [VOLUME] = AUDIO,
    [CAR] = IBUS, [ENGINE] = IBUS, [WARNINGS] = IBUS, [REQUEST] = IBUS
};
static const char menu_title[] = "NavBridge";
/* The root's rows: NavBridge opens its own page, each other row the page of its number. */
static const char *const titles[] = { menu_title, "Settings", "Audio", "Video", "GNSS", "System", "IBUS" };
enum { ITEM_BACK = INDEX_ROWS, ITEM_EMPTY, ITEM_FEEDBACK, ITEM_LEVEL };
#define LEVEL_SLOT 7u
/* The radio's TMC index runs down the left column, then down the right. */
static const uint8_t submenu_items[INDEX_ROWS] = {
    0, 1, ITEM_EMPTY, ITEM_BACK,
    2, 3, ITEM_FEEDBACK, [LEVEL_SLOT] = ITEM_LEVEL
};
/* What to ask the Pi for; nothing (0) for the I-Bus pages. */
static const char *const requests[] = {
    "", "EVT MENU_GET section=SETTINGS", "EVT MENU_GET section=AUDIO",
    "EVT MENU_GET section=VIDEO", "EVT MENU_GET section=GNSS", "EVT MENU_GET section=SYSTEM", 0,
    "EVT MENU_GET section=PHONES", "EVT MENU_GET section=PHONES", "EVT MENU_GET section=WIRELESS",
    "EVT MENU_GET section=PHONES", [VOLUME] = "EVT MENU_GET section=AUDIO", [REQUEST] = 0
};
static const char *const format[] = { "16:9", "4:3", 0 };
static const char *const toggle[] = { "Off", "On", 0 };
static const char waiting[] = "...";

/* What a press does. CYCLE: the next of a setting's choices; nothing for a reading. */
enum action {
    CYCLE, PROJECT, PAIR, OPEN_PHONES, OPEN_PHONE, OPEN_WIRELESS, REVEAL,
    NEXT,           /* the app has the choices: it steps to the next one */ OPEN_PERCENT, OPEN_GAIN,
    PHONE_COMMAND,  /* MENU_SET of the open phone, its label as the value */
    OPEN_CAR, OPEN_ENGINE, OPEN_WARNINGS, OPEN_REQUEST,
    ASK_BATTERY, ASK_OIL,  /* no value until a press asks the car for it */
    /* The car's readings, from the I-Bus: a press does nothing. Keep them last, and the
     * warnings last of them. */
    READ_SPEED, READ_OUTSIDE, READ_HANDBRAKE, READ_LIGHTS,
    READ_RPM, READ_COOLANT, READ_CONSUMPTION, READ_RANGE,
    READ_OIL_PRESSURE, READ_OIL_LEVEL, READ_ENGINE, READ_GEARBOX
};
struct field {
    enum page page;
    const char *key;  /* 0: a row with no value from the Pi */
    const char *label;
    const char *const *choices;
    enum action action;
};
static const struct field fields[] = {
    { SETTINGS, "REVERSE", "Reverse", 0, NEXT },  /* left column */
    { SETTINGS, "BODY_TYPE", "Body", 0, NEXT },
    { SETTINGS, "AUTO_SWITCH", "Autoswitch", toggle, CYCLE },  /* right column */
    { SETTINGS, "GNSS_RATE", "GNSS rate", 0, NEXT },
    { AUDIO, "SPEAKERS", "Speakers", 0, OPEN_PERCENT },
    { AUDIO, "MIC", "Mic", 0, OPEN_PERCENT },
    { AUDIO, "CALLS", "Calls", 0, OPEN_GAIN },
    { VIDEO, "UI_SIZE", "UI size", 0, NEXT },
    { VIDEO, "CODEC", "Codec", 0, NEXT },
    { VIDEO, "FORMAT", "Display", format, CYCLE },
    { VIDEO, "THEME", "Theme", 0, NEXT },
    { GNSS, "FIX", "Fix", 0, CYCLE },
    { GNSS, "SATS", "Sats", 0, CYCLE },
    { GNSS, "LAT", "Lat", 0, CYCLE },
    { GNSS, "LON", "Lon", 0, CYCLE },
    { SYSTEM, "MODEL", "Pi", 0, CYCLE },
    { SYSTEM, "CPU", "CPU", 0, CYCLE },
    { SYSTEM, "TEMP", "Temp", 0, CYCLE },
    { SYSTEM, "RAM", "RAM", 0, CYCLE },
    { NAVBRIDGE, 0, "AA - CarPlay", 0, PROJECT },  /* left column */
    { NAVBRIDGE, 0, "Wireless", 0, OPEN_WIRELESS },
    { NAVBRIDGE, "PAIRING", "Pair phone", 0, PAIR },  /* right column; the seconds left while pairing */
    { NAVBRIDGE, 0, "Paired phones", 0, OPEN_PHONES },
    { WIRELESS, "WIRELESS", "Enable", toggle, CYCLE },
    { WIRELESS, "PASSWORD", "Password", 0, REVEAL },  /* hidden until pressed */
    { PHONES, "PHONE1", "", 0, OPEN_PHONE },  /* a phone's name, no label */
    { PHONES, "PHONE2", "", 0, OPEN_PHONE },
    { PHONES, "PHONE3", "", 0, OPEN_PHONE },
    { PHONES, "PHONE4", "", 0, OPEN_PHONE },
    { PHONE, 0, "Disconnect", 0, PHONE_COMMAND },
    { PHONE, 0, "Forget", 0, PHONE_COMMAND },
    { IBUS, 0, "Car", 0, OPEN_CAR },  /* left column */
    { IBUS, 0, "Engine", 0, OPEN_ENGINE },
    { IBUS, 0, "Warnings", 0, OPEN_WARNINGS },  /* right column */
    { IBUS, 0, "Request", 0, OPEN_REQUEST },
    { CAR, 0, "Speed", 0, READ_SPEED },
    { CAR, 0, "Outside", 0, READ_OUTSIDE },
    { CAR, 0, "Handbrake", 0, READ_HANDBRAKE },
    { CAR, 0, "Lights", 0, READ_LIGHTS },
    { ENGINE, 0, "RPM", 0, READ_RPM },
    { ENGINE, 0, "Coolant", 0, READ_COOLANT },
    { ENGINE, 0, "Avg", 0, READ_CONSUMPTION },
    { ENGINE, 0, "Range", 0, READ_RANGE },
    { WARNINGS, 0, "Oil press", 0, READ_OIL_PRESSURE },
    { WARNINGS, 0, "Oil level", 0, READ_OIL_LEVEL },
    { WARNINGS, 0, "Engine", 0, READ_ENGINE },
    { WARNINGS, 0, "Gearbox", 0, READ_GEARBOX },
    { REQUEST, 0, "Battery", 0, ASK_BATTERY },
    { REQUEST, 0, "Oil temp", 0, ASK_OIL }
};
#define FIELD_COUNT (sizeof fields / sizeof fields[0])

static struct field_value {
    char text[ROW_WIDTH + 1u];
    uint32_t received;
    const char *const *next_from_readback;
    const char *const *last_sent_choice;
    uint32_t sent_at;
} values[FIELD_COUNT];
static int (*send_display)(const uint8_t *, uint32_t);
static int (*send_event)(const char *);
static void (*switch_to_pi)(void);
static const vehicle_t *car;  /* what the I-Bus said last */
static enum page page;
static const struct field *phone;  /* the PHONE page's, from the PHONES list */
static const struct field *volume;  /* channel shown in the shared volume editor */
static int requested_volume;        /* last successful adjustment, -1 if none */
static int radio_screen, changing_source, visible, pi_picture, pi_power, host;
static int legacy_index, usb_busy, open_requested, password_shown;
static int ready, clear_index, request_due, flush_due, car_due;
enum {
    WRITE_TITLE = 1u, WRITE_STATUS = 2u, FLUSH_HEADER = 4u,
    CLEAR_INDEX_TITLE = 8u, CLEAR_LEGACY_TITLE = 16u
};
static unsigned header_pending;
static uint8_t occupied, dirty;
static uint32_t last_request, busy_since, car_read;

static unsigned content_count(void)
{
    if (page == ROOT) return sizeof titles / sizeof titles[0];
    if (page == VOLUME) return 2;
    unsigned n = 0;
    for (unsigned i = 0; i < FIELD_COUNT; i++) n += fields[i].page == page;
    return n;
}

static unsigned item_at(unsigned slot)
{
    return page == ROOT ? slot : submenu_items[slot];
}

static void redraw(void)
{
    unsigned count = content_count();
    occupied = 0;
    for (unsigned slot = 0; slot < INDEX_ROWS; slot++) {
        unsigned item = item_at(slot);
        if (item < count || item == ITEM_BACK ||
            (item == ITEM_FEEDBACK && usb_busy) || (item == ITEM_LEVEL && page == VOLUME))
            occupied |= (uint8_t)(1u << slot);
    }
    dirty = occupied;
    flush_due = 1;
}

static unsigned submenu_title_clear(void)
{
    if (page == ROOT) return 0;
    return CLEAR_INDEX_TITLE | (legacy_index ? CLEAR_LEGACY_TITLE : 0u);
}

static void open_page(enum page next)
{
    page = next;
    ready = 0;
    usb_busy = 0;
    requested_volume = -1;
    password_shown = 0;
    request_due = car_due = 1;
    for (unsigned i = 0; i < FIELD_COUNT; i++) {
        if (!fields[i].key) values[i].text[0] = '\0';  /* the car's: read or asked for again */
    }
    header_pending &= ~(CLEAR_INDEX_TITLE | CLEAR_LEGACY_TITLE);
    if (visible) header_pending |= WRITE_STATUS | submenu_title_clear();
    redraw();
}

static void update_visibility(void)
{
    const int show = cdchanger_playing() && radio_screen && !changing_source && !pi_picture;
    if (visible == show) return;
    visible = show;
    header_pending = show ? WRITE_TITLE : 0;
    clear_index = !show;
    open_page(ROOT);
}

void cdc_menu_source(int pi_shown, int cm_on)
{
    if (!cdchanger_playing()) changing_source = 0;
    pi_picture = pi_shown;
    if (!pi_shown) open_requested = 0;
    if (pi_power != cm_on && visible) header_pending |= WRITE_STATUS;
    pi_power = cm_on;
    update_visibility();
    if (cdchanger_state() != CDCHANGER_ACTIVE) clear_index = 0;
}

static void set_radio_screen(int on)
{
    radio_screen = on;
    update_visibility();
    if (!on || changing_source) clear_index = 0;  /* the factory screen has taken over */
}

static const struct field *field_at(unsigned row)
{
    for (unsigned i = 0; i < FIELD_COUNT; i++) {
        if (fields[i].page == page && row-- == 0) return &fields[i];
    }
    return 0;
}

static void field_text(const struct field *field, char *out)
{
    const char *value = values[field - fields].text;  /* stays empty for a row without one */
    const char *label = field->label;
    if (field->action == REVEAL && value[0]) {
        if (password_shown) label = "";  /* the whole row for it */
        else value = "****";
    }
    if (!value[0] && (field->key || field->action >= READ_SPEED) && field->action != PAIR) value = "--";
    unsigned n = 0;
    for (const char *p = label; *p && n < ROW_WIDTH - 1u; p++) out[n++] = *p;
    if (n && *value) out[n++] = ' ';
    while (*value && n < ROW_WIDTH) out[n++] = *value++;
    out[n] = '\0';
}

static const char *row_text(unsigned row, char *out)
{
    if (page == ROOT) return titles[row];
    if (row == ITEM_BACK) return "Back";
    if (row == ITEM_FEEDBACK) return "USB busy";
    if (page == VOLUME) {
        if (row == ITEM_LEVEL) {
            const char *value = values[volume - fields].text;
            return *value ? value : "--";
        }
        if (volume->action == OPEN_GAIN) return row == 0 ? "+1 dB" : "-1 dB";
        return row == 0 ? "+10%" : "-10%";
    }
    field_text(field_at(row), out);
    return out;
}

static int send_edit(const struct field *field, const char *choice, uint32_t now)
{
    char line[64] = "EVT MENU_SET key=";
    strcat(line, field->key);
    strcat(line, " value=");
    strcat(line, choice);
    int busy = !send_event(line);
    if (busy) busy_since = now;
    else request_due = 1;
    if (usb_busy != busy) {
        usb_busy = busy;
        redraw();
    }
    return !busy;
}

/* Parse the Pi's mixer reading. Keep nonnumeric readbacks such as "Muted" display-only. */
static int read_volume(const struct field *field, const char *text, long *level)
{
    char *unit;
    *level = strtol(text, &unit, 10);
    if (unit == text) return 0;
    if (field->action == OPEN_PERCENT)
        return !strcmp(unit, "%") && *level >= 0 && *level <= 100;
    if (*unit == ' ') unit++;
    return !strcmp(unit, "dB");
}

static void adjust_volume(int direction, uint32_t now)
{
    struct field_value *value = &values[volume - fields];
    long level;
    if (!host || now - value->received >= EXPIRY_MS || !read_volume(volume, value->text, &level)) return;
    if (requested_volume >= 0 && now - value->sent_at < REQUEST_MS) level = requested_volume;
    int gain = volume->action == OPEN_GAIN;
    int max = gain ? 10 : 100;
    /* Bring older out-of-range call gains back to the nearest supported endpoint. */
    int target;
    if (level < 0) target = 0;
    else if (level > max) target = max;
    else {
        target = (int)level + direction * (gain ? 1 : 10);
        if (target < 0) target = 0;
        if (target > max) target = max;
    }
    if (target == level) return;
    char text[ROW_WIDTH + 1u];
    char *p = text;
    if (gain && target) *p++ = '+';
    p = put_u32(p, (unsigned)target);
    strcpy(p, gain ? " dB" : "%");
    if (send_edit(volume, text, now)) {
        requested_volume = target;
        value->sent_at = now;
    }
}

static const char *const *next_choice(const struct field *field, const char *value)
{
    const char *const *choice = field->choices;
    while (*choice && strcmp(value, *choice)) choice++;
    if (!*choice) return 0;
    return choice[1] ? choice + 1 : field->choices;
}

static void cycle_setting(const struct field *field, uint32_t now)
{
    struct field_value *value = &values[field - fields];
    const char *const *next = value->next_from_readback;
    if (!host || !next || now - value->received >= EXPIRY_MS) return;

    /* A burst can outpace MENU VALUE replies. Keep cycling from the last successful
     * send during the burst, then resume from the Pi's current value. */
    const char *const *current = value->last_sent_choice;
    if (current && now - value->sent_at < REQUEST_MS)
        next = current[1] ? current + 1 : field->choices;
    if (send_edit(field, *next, now)) {
        value->last_sent_choice = next;
        value->sent_at = now;
    }
}

static void changed(unsigned i);

static void select_row(unsigned slot, uint32_t now)
{
    if (slot >= INDEX_ROWS || !(occupied & (1u << slot))) return;
    unsigned row = item_at(slot);
    if (page == ROOT) {
        open_page(row == 0 ? NAVBRIDGE : (enum page)row);
        return;
    }
    if (row == ITEM_BACK) {
        open_page(parent[page]);
        return;
    }
    if (row == ITEM_FEEDBACK || row == ITEM_LEVEL) return;
    if (page == VOLUME) {
        adjust_volume(row == 0 ? 1 : -1, now);
        return;
    }
    const struct field *field = field_at(row);
    const char *value = values[field - fields].text;
    switch (field->action) {
    case OPEN_GAIN:
    case OPEN_PERCENT:
        volume = field;
        open_page(VOLUME);
        break;
    case PROJECT:
        if (pi_power) {
            open_requested = host;
            switch_to_pi();
            cdc_menu_source(1, pi_power);
        }
        break;
    case NEXT:  /* from a value the app still reports */
        if (host && value[0] && now - values[field - fields].received < EXPIRY_MS)
            send_edit(field, "Next", now);
        break;
    case PAIR:  /* start pairing, or stop it while the seconds left show */
        if (host) send_edit(field, value[0] ? "Off" : "On", now);
        break;
    case OPEN_PHONES:
        open_page(PHONES);
        break;
    case OPEN_PHONE:
        if (value[0]) {
            phone = field;
            open_page(PHONE);
        }
        break;
    case PHONE_COMMAND:  /* back to the list once sent */
        if (host && values[phone - fields].text[0] && send_edit(phone, field->label, now))
            open_page(PHONES);
        break;
    case OPEN_WIRELESS:
        open_page(WIRELESS);
        break;
    case OPEN_CAR:
        open_page(CAR);
        break;
    case OPEN_ENGINE:
        open_page(ENGINE);
        break;
    case OPEN_WARNINGS:
        open_page(WARNINGS);
        break;
    case OPEN_REQUEST:
        open_page(REQUEST);
        break;
    case ASK_BATTERY:  /* one answer has both: a press on the other row joins the request */
    case ASK_OIL:
        strcpy(values[field - fields].text, waiting);
        changed((unsigned)(field - fields));
        lm_ask(now);
        break;
    case REVEAL:  /* show or hide; hidden again on the next page */
        if (value[0]) {
            password_shown = !password_shown;
            changed((unsigned)(field - fields));
        }
        break;
    default:
        if (field->choices) cycle_setting(field, now);
        break;
    }
}

/* Older broadcasts embed the factory track and disc labels between control bytes. */
static unsigned broadcast_header_fields(const uint8_t *f, uint32_t len)
{
    unsigned pending = 0;
    for (uint32_t i = 6; i < len - 1u; i++) {
        unsigned left = len - 1u - i;  /* exclude checksum */
        if (left >= 5u && !memcmp(f + i, "TR 01", 5)) pending |= WRITE_TITLE;
        if ((left >= 3u && !memcmp(f + i, "CD1", 3)) ||
            (left >= 4u && !memcmp(f + i, "CD 1", 4))) pending |= WRITE_STATUS;
    }
    return pending;
}

int cdc_menu_frame(uint32_t bus, const uint8_t *f, uint32_t len, uint32_t now)
{
    if (len < 5u) return 0;
    if (bus == IBUS_NAV && len == 6u && f[0] == GT && f[2] == IBUS_ADDR_RAD && f[3] == 0x45) {
        const int legacy = !(f[4] & 0x10u);
        if (legacy_index != legacy) {
            legacy_index = legacy;
            if (visible) header_pending = WRITE_TITLE | WRITE_STATUS | submenu_title_clear();
        }
        set_radio_screen(!(f[4] & 1u));
        return 0;
    }
    if (bus == IBUS_CAR) {
        /* Radios can send the main title directly to the GT or by local broadcast.
         * Forward area writes (they can carry other fields) and repaint afterwards. */
        if (visible && f[0] == IBUS_ADDR_RAD && (f[2] == GT || f[2] == IBUS_ADDR_LOC)) {
            if (len > 7u && (f[3] == 0x23 || f[3] == 0x24)) {
                header_pending |= (f[4] == HEADER_LAYOUT || f[4] == 0xC4)
                    ? WRITE_TITLE | WRITE_STATUS : broadcast_header_fields(f, len);
            } else if (len >= 8u && (f[3] == 0x21 || f[3] == 0xA5) &&
                       f[4] == HEADER_LAYOUT && f[5] == 1) {
                unsigned zone = f[6] & 0x1Fu;
                if (f[6] & 0x20u) {
                    header_pending |= WRITE_TITLE | WRITE_STATUS | submenu_title_clear();
                } else if (len > 8u && legacy_index && page != ROOT && zone == MENU_TITLE_FIELD) {
                    if (f[2] == GT && !memchr(f + 7, 0x06, len - 8u)) return 1;
                    header_pending |= CLEAR_LEGACY_TITLE;
                } else if (len > 8u && zone <= DISC_FIELD) {
                    /* Let compound writes and broadcasts reach their other fields
                     * or recipients, then restore the menu-owned header zones. */
                    int compound = memchr(f + 7, 0x06, len - 8u) != 0;
                    if (f[2] == GT && !compound) return 1;
                    if (zone == 0) header_pending |= WRITE_TITLE;
                    if (zone == DISC_FIELD || compound) header_pending |= WRITE_STATUS;
                }
            }
        }
        static const uint8_t menu[] = { 0x48, 0x34 };
        static const uint8_t play[] = { 0x38, 0x03 };
        if (ibus_is(f, len, IBUS_ADDR_RAD, CDC, play, sizeof play)) {
            changing_source = 0;  /* CD mode again, even if the radio never stopped the CD */
        } else if (ibus_is_bmbt_rad_button(f, len, 0x30)) {
            changing_source = 0;
            set_radio_screen(1);
        } else if (ibus_is_bmbt_rad_button(f, len, 0x21) || ibus_is_bmbt_rad_button(f, len, 0x31)
                   || ibus_is_bmbt_rad_button(f, len, 0x23)) {
            /* AM, FM or MODE: leave the screen to the radio, as without the menu. */
            changing_source = cdchanger_playing();
            set_radio_screen(1);
        } else if (ibus_is_back_to_nav(f, len) ||
                   (!pi_picture && ibus_is(f, len, IBUS_ADDR_BMBT, IBUS_ADDR_LOC, menu, sizeof menu))) {
            set_radio_screen(0);
        } else if (f[0] == IBUS_ADDR_RAD && f[2] == GT && len >= 6u) {
            if (f[3] == 0x37) set_radio_screen(0);  /* tone / select */
            if (f[3] == 0x46) {
                if (f[4] == 1 || f[4] == 2) set_radio_screen(0);
                if (f[4] == 0 || f[4] == 4 || f[4] == 8 || f[4] == 12) set_radio_screen(1);
                /* The radio just cleared the menu body. Repaint after its frame. */
                if (visible && f[4] == 12) {
                    header_pending |= WRITE_TITLE | WRITE_STATUS | submenu_title_clear();
                    redraw();
                }
            }
            /* The CDC disc list shares the radio index area. */
            if (visible && (f[3] == 0x21 || f[3] == 0xA5) &&
                (f[4] == 0x60 || f[4] == INDEX_LAYOUT)) return 1;
        }
    } else if (f[0] == GT && f[2] == IBUS_ADDR_RAD) {
        if (visible && len == 8u && f[3] == 0x31 && f[4] == INDEX_LAYOUT && f[5] == 0) {
            /* Index press then release. Only the release activates a row. */
            if (ready && (f[6] & 0xF0u) == 0x40u) select_row(f[6] & 0x0Fu, now);
            return 1;
        }
    }
    return 0;
}

void cdc_menu_host(int enabled)
{
    if (visible && host != enabled) header_pending |= WRITE_STATUS;
    host = enabled;
    requested_volume = -1;
    usb_busy = 0;
    open_requested = 0;
    for (unsigned i = 0; i < FIELD_COUNT; i++) {
        if (fields[i].key) memset(&values[i], 0, sizeof values[i]);  /* not the car's */
    }
    request_due = 1;
    if (visible && page != ROOT) redraw();
}

static void changed(unsigned i)
{
    if (!visible) return;
    if (page == VOLUME && &fields[i] == volume) {
        dirty |= (uint8_t)(1u << LEVEL_SLOT);
        flush_due = 1;
        return;
    }
    if (page != fields[i].page) return;
    unsigned row = 0;
    for (unsigned j = 0; j < i; j++) row += fields[j].page == page;
    for (unsigned slot = 0; slot < INDEX_ROWS; slot++) {
        if (item_at(slot) == row) {
            dirty |= (uint8_t)(1u << slot);
            flush_due = 1;
            break;
        }
    }
}

/* A value with one decimal, kept in tenths. */
static void put_tenths(char *out, int16_t value, const char *unit)
{
    if (value == VEHICLE_UNKNOWN) return;
    out = put_u32(out, (uint32_t)value / 10u);
    *out++ = '.';
    strcpy(put_u32(out, (uint32_t)value % 10u), unit);
}

static void put_flag(char *out, int16_t value, const char *no, const char *yes)
{
    if (value != VEHICLE_UNKNOWN) strcpy(out, value ? yes : no);
}

/* One of the car's readings as its row shows it; empty when the car has not said it. */
static void car_text(enum action reading, char *out)
{
    /* With the ignition off, the last speed, RPM and warnings heard are no longer true. */
    const int key_off = car->ign == VEHICLE_IGN_OFF || car->ign == VEHICLE_IGN_ACC;
    int32_t value = VEHICLE_UNKNOWN;
    const char *unit = "";
    *out = '\0';
    if (key_off && (reading == READ_SPEED || reading == READ_RPM || reading >= READ_OIL_PRESSURE)) return;
    switch (reading) {
    case READ_RPM:     value = car->rpm; break;
    case READ_COOLANT: value = car->coolant; unit = " C"; break;
    case READ_RANGE:   value = car->range; unit = " km"; break;
    case READ_OUTSIDE: value = car->outside; unit = " C"; break;
    case READ_SPEED:
        value = car->kmh == 0xFF * 2 ? VEHICLE_UNKNOWN : car->kmh;  /* FF: not valid */
        unit = " km/h";
        break;
    case READ_CONSUMPTION:  put_tenths(out, car->consumption, " L/100"); return;
    case READ_HANDBRAKE:    put_flag(out, car->handbrake, "Off", "On"); return;
    case READ_OIL_PRESSURE: put_flag(out, car->oil_pressure, "OK", "Low"); return;
    case READ_OIL_LEVEL:    put_flag(out, car->oil_level, "OK", "Low"); return;
    case READ_ENGINE:       put_flag(out, car->engine, "OK", "Fault"); return;
    case READ_GEARBOX:      put_flag(out, car->gearbox, "OK", "Fault"); return;
    case READ_LIGHTS:
        if (car->parking != VEHICLE_UNKNOWN)
            strcpy(out, car->high ? "High" : car->low ? "Low" : car->parking ? "Parking" : "Off");
        return;
    default:
        return;
    }
    if (value != VEHICLE_UNKNOWN) strcpy(put_i32(out, value), unit);
}

/* The open page's readings, if it has any of the car's. */
static void read_car(uint32_t now)
{
    if (!car_due && now - car_read < CAR_REFRESH_MS) return;
    car_due = 0;
    car_read = now;
    for (unsigned i = 0; i < FIELD_COUNT; i++) {
        if (fields[i].page != page || fields[i].action < READ_SPEED) continue;
        char text[20];  /* the longest: -32767 km/h */
        car_text(fields[i].action, text);
        text[ROW_WIDTH] = '\0';
        if (strcmp(values[i].text, text)) {
            strcpy(values[i].text, text);
            changed(i);
        }
    }
}

/* The answer to a press under Request, or "--" when none came. */
static void read_answer(void)
{
    if (page != REQUEST || lm_busy()) return;
    for (unsigned i = 0; i < FIELD_COUNT; i++) {
        char *const text = values[i].text;
        if (fields[i].page != page || strcmp(text, waiting)) continue;
        strcpy(text, "--");
        if (fields[i].action == ASK_BATTERY) put_tenths(text, lm_battery(), " V");
        else if (lm_oil() != VEHICLE_UNKNOWN) strcpy(put_i32(text, lm_oil()), " C");
        changed(i);
    }
}

int cdc_menu_value(const char *arg, uint32_t now)
{
    if (!host) return 0;
    const char *space = strchr(arg, ' ');
    if (!space || space == arg) return 0;
    const char *value = space + 1;
    size_t n = strlen(value);
    if (!n || n > ROW_WIDTH) return 0;
    for (size_t j = 0; j < n; j++) {
        if ((unsigned char)value[j] < 0x20 || (unsigned char)value[j] > 0x7E) return 0;
    }
    for (unsigned i = 0; i < FIELD_COUNT; i++) {
        const struct field *field = &fields[i];
        if (!field->key) continue;
        if (strlen(field->key) != (size_t)(space - arg) || strncmp(field->key, arg, space - arg)) continue;
        if (strcmp(value, "-") == 0) value = "";
        const char *const *next = 0;
        if (*value && field->choices) {
            next = next_choice(field, value);
            if (!next) return 0;
        }
        if (page == VOLUME && field == volume) {
            long level;
            if (!read_volume(field, value, &level)) requested_volume = -1;
        }
        values[i].next_from_readback = next;
        if (!next) values[i].last_sent_choice = 0;
        if (strcmp(values[i].text, value)) {
            strcpy(values[i].text, value);
            changed(i);
        }
        values[i].received = now;
        return 1;
    }
    return 0;
}

static int send_gt(uint8_t command, uint8_t layout, uint8_t function, uint8_t index,
                   const uint8_t *text, unsigned n)
{
    uint8_t f[8u + ROW_WIDTH + INDEX_ROWS] = {
        IBUS_ADDR_RAD, 0, GT, command, layout, function, index
    };
    const unsigned start = command == 0x23 ? 6u : 7u;  /* area titles have no index */
    f[1] = (uint8_t)(start + n - 1u);
    if (n) memcpy(f + start, text, n);
    uint8_t sum = 0;
    for (unsigned i = 0; i < start + n; i++) sum ^= f[i];
    f[start + n] = sum;
    return send_display(f, start + n + 1u);
}

static void paint(void)
{
    if (header_pending & WRITE_TITLE) {
        /* Older GTs draw a 23 area title immediately. Newer GTs buffer header field
         * zero until a separate A5 flush of the header layout. */
        if (send_gt(legacy_index ? 0x23 : 0x21, HEADER_LAYOUT, legacy_index ? 0x30 : 1,
                    0x40, (const uint8_t *)menu_title, sizeof menu_title - 1u)) {
            header_pending &= ~WRITE_TITLE;
            if (!legacy_index) header_pending |= FLUSH_HEADER;
        }
        return;
    }
    if (header_pending & WRITE_STATUS) {
        const char *status = !pi_power ? "Off  " : host ? "Ready" : "Wait ";
        if (send_gt(0xA5, HEADER_LAYOUT, 1, DISC_FIELD, (const uint8_t *)status, 5u)) {
            header_pending &= ~WRITE_STATUS;
            header_pending |= FLUSH_HEADER;
        }
        return;
    }
    if (header_pending & CLEAR_LEGACY_TITLE) {
        /* Older displays can retain the title in buffered radio header field 9. */
        static const uint8_t spaces[] = "                    ";
        if (send_gt(0xA5, HEADER_LAYOUT, 1, 0x40u | MENU_TITLE_FIELD, spaces, sizeof spaces - 1u)) {
            header_pending &= ~CLEAR_LEGACY_TITLE;
            header_pending |= FLUSH_HEADER;
        }
        return;
    }
    if (header_pending & CLEAR_INDEX_TITLE) {
        static const uint8_t empty_title[] = { 0x06, 0x06 };
        if (send_gt(0x21, INDEX_LAYOUT, 0, MENU_TITLE_FIELD, empty_title, sizeof empty_title))
            header_pending &= ~CLEAR_INDEX_TITLE;
        return;
    }
    if (header_pending & FLUSH_HEADER) {
        if (send_gt(0xA5, HEADER_LAYOUT, 1, 0, 0, 0)) header_pending &= ~FLUSH_HEADER;
        return;
    }
    if (!dirty) {
        if (flush_due && send_gt(0xA5, INDEX_LAYOUT, 1, 0, 0, 0)) {
            flush_due = 0;
            ready = 1;
        }
        return;
    }
    unsigned row = 0;
    while (!(dirty & (1u << row))) row++;
    char label[ROW_WIDTH + 1u];
    const char *text = row_text(item_at(row), label);
    uint8_t data[ROW_WIDTH + INDEX_ROWS];
    unsigned n = 0;
    while (*text && n < ROW_WIDTH) data[n++] = (uint8_t)*text++;
    while (n < ROW_WIDTH) data[n++] = ' ';
    data[n++] = 0x06;  /* advance the field, clearing old trailing text */
    unsigned next = row + 1u;
    while (next < INDEX_ROWS && !(occupied & (1u << next))) {
        data[n++] = 0x06;  /* leave unused slots empty and skip them with the knob */
        next++;
    }
    /* Earlier MK3 software commits a full list on the final, unbuffered index. */
    const unsigned buffer = legacy_index && next == INDEX_ROWS ? 0u : 0x40u;
    if (send_gt(0x21, INDEX_LAYOUT, 0, (uint8_t)(buffer + row), data, n)) dirty &= (uint8_t)~(1u << row);
}

void cdc_menu_poll(uint32_t now)
{
    if (open_requested && send_event("EVT MENU_OPEN")) open_requested = 0;
    if (clear_index) {
        if (send_gt(0x21, INDEX_LAYOUT, 0, 0x20, 0, 0)) clear_index = 0;
        return;
    }
    if (!visible) return;
    read_car(now);
    read_answer();
    if (host && page != ROOT) {
        if (requests[page] && (request_due || now - last_request >= REQUEST_MS) && send_event(requests[page])) {
            last_request = now;
            request_due = 0;
            /* The Pi is reachable again. Keep a refused press visible for a while. */
            if (usb_busy && now - busy_since >= REQUEST_MS) {
                usb_busy = 0;
                redraw();
            }
        }
        for (unsigned i = 0; i < FIELD_COUNT; i++) {
            if (fields[i].key && values[i].text[0] && now - values[i].received >= EXPIRY_MS) {
                if (page == VOLUME && &fields[i] == volume) requested_volume = -1;
                values[i].text[0] = '\0';
                values[i].next_from_readback = 0;
                values[i].last_sent_choice = 0;
                changed(i);
            }
        }
    }
    paint();
}

void cdc_menu_init(int (*display)(const uint8_t *, uint32_t), int (*event)(const char *),
                   void (*show_pi)(void), const vehicle_t *readings)
{
    car = readings;
    send_display = display;
    send_event = event;
    switch_to_pi = show_pi;
    changing_source = visible = pi_picture = pi_power = clear_index = 0;
    radio_screen = 1;
    legacy_index = 1;
    header_pending = 0;
    open_page(ROOT);
    cdc_menu_host(0);
}
