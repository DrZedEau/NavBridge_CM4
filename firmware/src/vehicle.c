/* SPDX-License-Identifier: GPL-2.0-only
 *
 * What the I-Bus frames say (see vehicle.h).
 */
#include "vehicle.h"

#define CLUSTER 0x80u
#define LIGHTS  0xD0u
#define PDC     0x60u
#define BMBT    0xF0u
#define WHEEL   0x50u
#define RADIO   0x68u
#define CHANGER 0x18u

void vehicle_init(vehicle_t *v)
{
#define U VEHICLE_UNKNOWN
    static const vehicle_t unknown = { U, U, U, U, U, U, U, U, U, U, U, U,
                                       U, U, U, U,
                                       { U, U, U, U, U, U, U, U } };
#undef U
    *v = unknown;
}

static uint32_t set(int16_t *field, int32_t value, uint32_t topic)
{
    if (value < -32767 || value > 32767) {
        value = VEHICLE_UNKNOWN;
    }
    if (*field == value) {
        return 0;
    }
    *field = (int16_t)value;
    return topic;
}

static int blank(uint8_t c)
{
    return c <= ' ';
}

static int digit(uint8_t c)
{
    return c >= '0' && c <= '9';
}

/* A number as the cluster shows it, in tenths: " 473" is 4730, "13.2" is 132. Some
 * clusters add the unit, which must then be unit (any case). Dashes, no number or another
 * unit (miles, mpg) give -1. */
static int32_t tenths(const uint8_t *t, uint32_t n, const char *unit)
{
    while (n != 0u && blank(t[n - 1u])) {
        n--;
    }
    while (n != 0u && blank(*t)) {
        t++;
        n--;
    }
    uint32_t i = 0;
    int32_t value = 0;
    for (; i < n && digit(t[i]); i++) {
        if (i == 5u) {
            return -1;
        }
        value = value * 10 + (t[i] - '0');
    }
    if (i == 0u) {
        return -1;
    }
    value *= 10;
    if (i < n && t[i] == '.') {
        if (i + 1u == n || !digit(t[i + 1u])) {
            return -1;
        }
        value += t[i + 1u] - '0';
        i += 2u;
        if (i < n && (digit(t[i]) || t[i] == '.')) {
            return -1;  /* one decimal only */
        }
    }
    while (i < n && blank(t[i])) {
        i++;
    }
    if (i == n) {
        return value;
    }
    for (; i < n && *unit != '\0'; i++, unit++) {
        const uint8_t c = t[i] >= 'a' && t[i] <= 'z' ? (uint8_t)(t[i] - 'a' + 'A') : t[i];
        if (c != (uint8_t)*unit) {
            return -1;
        }
    }
    return i == n && *unit == '\0' ? value : -1;
}

uint32_t vehicle_frame(vehicle_t *v, const uint8_t *frame, uint32_t len)
{
    if (len < 5u) {
        return 0;
    }
    const uint8_t *m = frame + 3;  /* the message: its id, then its data */
    const uint32_t n = len - 4u;   /* without the checksum */
    uint32_t changed = 0;

    if (frame[0] == CLUSTER && m[0] == 0x11u && n >= 2u) {
        /* Bit 0: position 1 (terminal R); bit 1: position 2 (terminal 15); bit 2: start. */
        const int32_t ign = m[1] & 0x04u ? VEHICLE_IGN_START : m[1] & 0x02u ? VEHICLE_IGN_ON
                          : m[1] & 0x01u ? VEHICLE_IGN_ACC : VEHICLE_IGN_OFF;
        changed |= set(&v->ign, ign, VEHICLE_IGN);
    } else if (frame[0] == CLUSTER && m[0] == 0x18u && n >= 3u) {
        changed |= set(&v->kmh, m[1] * 2, VEHICLE_SPEED);
        changed |= set(&v->rpm, m[2] * 100, VEHICLE_SPEED);
    } else if (frame[0] == CLUSTER && m[0] == 0x19u && n >= 3u) {
        changed |= set(&v->outside, (int8_t)m[1], VEHICLE_TEMP);
        changed |= set(&v->coolant, (int8_t)m[2], VEHICLE_TEMP);
    } else if (frame[0] == CLUSTER && m[0] == 0x24u && n >= 3u && m[1] == 0x06u) {
        /* The on-board computer's values, as text after a byte of display flags. */
        const int32_t t = tenths(m + 3, n - 3u, "KM");
        changed |= set(&v->range, t < 0 ? VEHICLE_UNKNOWN : t / 10, VEHICLE_OBC);
    } else if (frame[0] == CLUSTER && m[0] == 0x24u && n >= 3u && m[1] == 0x04u) {
        const int32_t t = tenths(m + 3, n - 3u, "L/100");
        changed |= set(&v->consumption, t < 0 ? VEHICLE_UNKNOWN : t, VEHICLE_OBC);
    } else if (frame[0] == CLUSTER && m[0] == 0x13u && n >= 2u) {
        /* The handbrake is the first byte's lowest bit. The next byte's high half is the
         * gearbox's position, 1 in reverse with a manual one too. */
        changed |= set(&v->handbrake, m[1] & 0x01u, VEHICLE_SENSORS);
        changed |= set(&v->reverse, n >= 3u && (m[2] >> 4) == 1u, VEHICLE_SENSORS);
        set(&v->oil_pressure, (m[1] & 0x02u) != 0u, 0);
        set(&v->gearbox, (m[1] & 0x10u) != 0u, 0);
        if (n >= 8u) {
            /* Seven data bytes instead of three. The sixth's top bit: the cluster has no
             * valid data for these. 0x04 is the diesel's injection, 0x02 the petrol engine. */
            const int valid = (m[6] & 0x80u) == 0u;
            set(&v->engine, valid ? (m[4] & 0x06u) != 0u : VEHICLE_UNKNOWN, 0);
            set(&v->oil_level, valid ? (m[6] & 0x01u) != 0u : VEHICLE_UNKNOWN, 0);
        }
    } else if (frame[0] == LIGHTS && m[0] == 0x5Bu && n >= 2u) {
        changed |= set(&v->parking, (m[1] & 0x01u) != 0u, VEHICLE_LIGHTS);
        changed |= set(&v->low, (m[1] & 0x02u) != 0u, VEHICLE_LIGHTS);
        changed |= set(&v->high, (m[1] & 0x04u) != 0u, VEHICLE_LIGHTS);
    } else if (frame[0] == PDC && m[0] == 0xA0u && n >= 10u) {
        /* After the first data byte: rear left, rear right, rear centre left, rear centre
         * right, front left, front right, front centre left, front centre right. */
        static const uint8_t at[8] = { 6, 8, 9, 7, 2, 4, 5, 3 };
        for (uint32_t i = 0; i < 8u; i++) {
            changed |= set(&v->pdc[i], m[at[i]], VEHICLE_PDC);
        }
    }
    return changed;
}

static const char *panel_button(uint8_t id)
{
    switch (id) {
    case 0x00: return "next";
    case 0x10: return "previous";
    case 0x11: return "preset_1";
    case 0x01: return "preset_2";
    case 0x12: return "preset_3";
    case 0x02: return "preset_4";
    case 0x13: return "preset_5";
    case 0x03: return "preset_6";
    case 0x05: return "knob_press";
    case 0x07: return "clock";
    case 0x14: return "tape_direction";
    case 0x34: return "menu";
    default: return 0;
    }
}

int vehicle_button(const uint8_t *frame, uint32_t len, const char **name,
                   button_phase_t *phase, uint8_t *steps)
{
    if (len < 6u) {
        return 0;
    }
    const uint8_t id = frame[3];
    const uint8_t code = frame[4];
    *steps = 1;
    if (frame[0] == BMBT && id == 0x48u) {
        /* The low six bits name the button, 0x40 marks it held and 0x80 released. */
        *name = panel_button(code & 0x3Fu);
        *phase = code & 0x80u ? BUTTON_RELEASE : code & 0x40u ? BUTTON_HOLD : BUTTON_PRESS;
    } else if (frame[0] == BMBT && id == 0x49u && (code & 0x0Fu) != 0u) {
        /* The top bit means clockwise, the low half counts detents. */
        *name = code & 0x80u ? "knob_right" : "knob_left";
        *phase = BUTTON_PRESS;
        *steps = code & 0x0Fu;
    } else if (frame[0] == WHEEL && id == 0x3Bu) {
        /* 0x10 marks a button held, 0x20 released. */
        switch (code & (uint8_t)~0x30u) {
        case 0x01: *name = "wheel_next"; break;
        case 0x08: *name = "wheel_previous"; break;
        case 0x80: *name = "wheel_send_end"; break;
        case 0x40: *name = "wheel_rt"; break;
        default: *name = 0; break;
        }
        *phase = code & 0x20u ? BUTTON_RELEASE : code & 0x10u ? BUTTON_HOLD : BUTTON_PRESS;
    } else {
        return 0;
    }
    return *name != 0;
}

const char *vehicle_changer_cmd(const uint8_t *frame, uint32_t len)
{
    if (len < 7u || frame[0] != RADIO || frame[2] != CHANGER || frame[3] != 0x38u) {
        return 0;
    }
    const uint8_t arg = frame[5];
    switch (frame[4]) {
    case 0x01: return "stop";
    case 0x02: return "pause";
    case 0x03: return "play";
    case 0x0A: return arg == 0x00u ? "next" : arg == 0x01u ? "previous" : 0;
    case 0x04: return arg == 0x00u ? "seek_back" : arg == 0x01u ? "seek_forward" : 0;
    default: return 0;
    }
}
