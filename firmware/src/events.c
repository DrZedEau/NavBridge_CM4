/* SPDX-License-Identifier: GPL-2.0-only
 *
 * The events the Pi gets over USB (see events.h).
 */
#include "events.h"
#include "cdchanger.h"
#include "pdc.h"
#include "put.h"
#include "vehicle.h"

/* The topics after vehicle.h's. */
#define TOPIC_RGB     (1u << 7)
#define TOPIC_CHANGER (1u << 8)
#define TOPIC_ALL     ((1u << 9) - 1u)

#define QUEUE_LEN  16u  /* power of two */
#define ACTION_MAX 64u  /* "EVT BTN name=wheel_send_end phase=release steps=1\n" is 50 */

static vehicle_t car;
static int16_t rgb, pdc, changer, playing;
static uint32_t pending;  /* the state topics to send */
static uint8_t on;
static char queue[QUEUE_LEN][ACTION_MAX];
static uint8_t queue_len[QUEUE_LEN];
static uint32_t queue_in, queue_out, dropped;

void events_init(void)
{
    vehicle_init(&car);
    rgb = pdc = changer = playing = VEHICLE_UNKNOWN;
    pending = 0;
    on = 0;
    queue_in = queue_out = dropped = 0;
}

void events_start(void)
{
    on = 1;
    pending = TOPIC_ALL;
    queue_out = queue_in;
}

void events_stop(void)
{
    on = 0;
    pending = 0;
    queue_out = queue_in;
}

void events_resend(void)
{
    if (on) {
        pending = TOPIC_ALL;
    }
}

int events_on(void)
{
    return on;
}

const vehicle_t *events_car(void)
{
    return &car;
}

uint32_t events_dropped(void)
{
    return dropped;
}

static void set(int16_t *field, int value, uint32_t topic)
{
    if (*field != value) {
        *field = (int16_t)value;
        pending |= topic;
    }
}

void events_action(const char *line)
{
    if (!on) {
        return;
    }
    if (queue_in - queue_out == QUEUE_LEN) {
        dropped++;
        return;
    }
    char *start = queue[queue_in % QUEUE_LEN];
    char *p = start;
    while (*line != '\0' && p < start + ACTION_MAX - 1) {
        *p++ = *line++;
    }
    *p++ = '\n';
    queue_len[queue_in % QUEUE_LEN] = (uint8_t)(p - start);
    queue_in++;
}

void events_frame(const uint8_t *frame, uint32_t len, int app_button, int changer_on)
{
    uint32_t changed = vehicle_frame(&car, frame, len);
    if ((changed & VEHICLE_PDC) && pdc != PDC_ASKING) {
        /* The distances are only shown while asking for them. */
        for (uint32_t i = 0; i < 8u; i++) {
            car.pdc[i] = VEHICLE_UNKNOWN;
        }
        changed &= ~VEHICLE_PDC;
    }
    pending |= changed;

    char line[ACTION_MAX];
    const char *name;
    button_phase_t phase;
    uint8_t steps;
    if (app_button && vehicle_button(frame, len, &name, &phase, &steps)) {
        static const char *const phases[] = { "press", "hold", "release" };
        char *p = put_str(put_str(line, "EVT BTN name="), name);
        p = put_str(put_str(p, " phase="), phases[phase]);
        *put_u32(put_str(p, " steps="), steps) = '\0';
        events_action(line);
    }
    const char *cmd = changer_on ? vehicle_changer_cmd(frame, len) : 0;
    if (cmd != 0) {
        *put_str(put_str(line, "EVT CHANGER_CMD cmd="), cmd) = '\0';
        events_action(line);
    }
}

void events_rgb(int pi_shown)
{
    set(&rgb, pi_shown != 0, TOPIC_RGB);
}

void events_pdc(int state)
{
    set(&pdc, state, VEHICLE_PDC);
    if (state != PDC_ASKING) {
        for (uint32_t i = 0; i < 8u; i++) {
            set(&car.pdc[i], VEHICLE_UNKNOWN, VEHICLE_PDC);
        }
    }
}

void events_changer(int state, int is_playing)
{
    set(&changer, state, TOPIC_CHANGER);
    set(&playing, is_playing != 0, TOPIC_CHANGER);
}

static char *put_num(char *p, const char *key, int16_t value)
{
    p = put_str(p, key);
    return value == VEHICLE_UNKNOWN ? put_str(p, "-") : put_i32(p, value);
}

static char *put_flag(char *p, const char *key, int16_t value)
{
    return put_str(put_str(p, key), value == VEHICLE_UNKNOWN ? "-" : value ? "on" : "off");
}

static char *put_choice(char *p, const char *key, int16_t value, const char *const *names,
                        int16_t count)
{
    return put_str(put_str(p, key), value >= 0 && value < count ? names[value] : "-");
}

/* The topic's line, '\n' included; returns its length. */
static uint32_t format(uint32_t topic, char *out)
{
    static const char *const ign[] = { "off", "acc", "on", "start" };
    static const char *const pdc_states[] = { "off", "on", "asking" };
    static const char *const changer_states[] = { "off", "wait", "on", "real" };
    static const char *const sides[] = { " fl=", " flc=", " frc=", " fr=",
                                         " rl=", " rlc=", " rrc=", " rr=" };
    char *p = out;

    switch (topic) {
    case VEHICLE_IGN:
        p = put_choice(put_str(p, "EVT IGN"), " state=", car.ign, ign, 4);
        break;
    case VEHICLE_SPEED:
        p = put_num(put_str(p, "EVT SPEED"), " kmh=", car.kmh);
        p = put_num(p, " rpm=", car.rpm);
        break;
    case VEHICLE_TEMP:
        p = put_num(put_str(p, "EVT TEMP"), " outside=", car.outside);
        p = put_num(p, " coolant=", car.coolant);
        break;
    case VEHICLE_OBC:
        p = put_num(put_str(p, "EVT OBC"), " range=", car.range);
        p = put_num(p, " consumption=", car.consumption);
        break;
    case VEHICLE_SENSORS:
        p = put_flag(put_str(p, "EVT SENSORS"), " handbrake=", car.handbrake);
        p = put_flag(p, " reverse=", car.reverse);
        break;
    case VEHICLE_LIGHTS:
        p = put_flag(put_str(p, "EVT LIGHTS"), " parking=", car.parking);
        p = put_flag(p, " low=", car.low);
        p = put_flag(p, " high=", car.high);
        break;
    case VEHICLE_PDC:
        p = put_choice(put_str(p, "EVT PDC"), " state=", pdc, pdc_states, 3);
        for (uint32_t i = 0; i < 8u; i++) {
            p = put_num(p, sides[i], car.pdc[i]);
        }
        break;
    case TOPIC_RGB:
        p = put_str(p, rgb == VEHICLE_UNKNOWN ? "EVT RGB source=-"
                       : rgb ? "EVT RGB source=rpi" : "EVT RGB source=nav");
        break;
    default:  /* TOPIC_CHANGER */
        p = put_choice(put_str(p, "EVT CHANGER"), " state=", changer, changer_states, 4);
        p = put_flag(p, " play=", playing);
        break;
    }
    *p++ = '\n';
    return (uint32_t)(p - out);
}

void events_poll(int (*write)(const char *line, uint32_t len))
{
    char line[128];  /* EVT PDC, the longest, is under 100 */

    if (!on) {
        return;
    }
    for (uint32_t topic = 1u; topic & TOPIC_ALL; topic <<= 1) {
        if (pending & topic) {
            if (!write(line, format(topic, line))) {
                return;
            }
            pending &= ~topic;
        }
    }
    while (queue_out != queue_in) {
        const uint32_t i = queue_out % QUEUE_LEN;
        if (!write(queue[i], queue_len[i])) {
            return;
        }
        queue_out++;
    }
}
