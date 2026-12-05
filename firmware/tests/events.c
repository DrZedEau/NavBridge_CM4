/* SPDX-License-Identifier: GPL-2.0-only
 *
 * PC test of the events (events.c, vehicle.c), with PROTOCOL.md's lines: make test-events.
 */
#include "cdchanger.h"
#include "events.h"
#include "pdc.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static char out[64][128];
static unsigned lines, taken, room = 1000;  /* room: the lines USB still takes */

static int usb_write(const char *line, uint32_t len)
{
    if (room == 0) return 0;
    room--;
    assert(len > 1 && len < sizeof out[0] && line[len - 1] == '\n' && lines < 64);
    memcpy(out[lines], line, len - 1);
    out[lines][len - 1] = '\0';
    lines++;
    return 1;
}

static void expect(const char *line)
{
    if (taken == lines) events_poll(usb_write);
    if (taken == lines || strcmp(out[taken], line) != 0) {
        fprintf(stderr, "expected: %s\n     got: %s\n", line, taken == lines ? "nothing" : out[taken]);
        exit(1);
    }
    if (++taken == lines) lines = taken = 0;
}

static void nothing(void)
{
    events_poll(usb_write);
    if (taken != lines) {
        fprintf(stderr, "expected nothing, got: %s\n", out[taken]);
        exit(1);
    }
}

/* bytes: source, destination, message; the length and checksum are added. */
static void feed(int app_button, int changer, const uint8_t *bytes, unsigned n)
{
    uint8_t f[64] = { bytes[0], (uint8_t)n, bytes[1] };
    memcpy(f + 3, bytes + 2, n - 2);
    for (unsigned i = 0; i < n + 1; i++) f[n + 1] ^= f[i];
    events_frame(f, n + 2, app_button, changer);
}

#define FRAME(app, changer, ...) do { \
        const uint8_t bytes_[] = { __VA_ARGS__ }; \
        feed(app, changer, bytes_, sizeof bytes_); \
    } while (0)
#define CAR(...) FRAME(0, 0, __VA_ARGS__)
#define BUTTON(...) FRAME(1, 0, __VA_ARGS__)
#define RADIO(...) FRAME(0, 1, __VA_ARGS__)

static void dump(void)
{
    expect("EVT IGN state=on");
    expect("EVT SPEED kmh=0 rpm=800");
    expect("EVT TEMP outside=7 coolant=85");
    expect("EVT OBC range=420 consumption=-");
    expect("EVT SENSORS handbrake=on reverse=off");
    expect("EVT LIGHTS parking=on low=on high=off");
    expect("EVT PDC state=off fl=- flc=- frc=- fr=- rl=- rlc=- rrc=- rr=-");
    expect("EVT RGB source=nav");
    expect("EVT CHANGER state=on play=on");
}

int main(void)
{
    /* Nothing known yet. */
    events_init();
    events_start();
    expect("EVT IGN state=-");
    expect("EVT SPEED kmh=- rpm=-");
    expect("EVT TEMP outside=- coolant=-");
    expect("EVT OBC range=- consumption=-");
    expect("EVT SENSORS handbrake=- reverse=-");
    expect("EVT LIGHTS parking=- low=- high=-");
    expect("EVT PDC state=- fl=- flc=- frc=- fr=- rl=- rlc=- rrc=- rr=-");
    expect("EVT RGB source=-");
    expect("EVT CHANGER state=- play=-");
    nothing();

    /* Before HELLO: the state is kept, nothing is sent, actions are not queued. */
    events_init();
    events_rgb(0);
    events_pdc(PDC_OFF);
    events_changer(CDCHANGER_ACTIVE, 1);
    CAR(0x80, 0xBF, 0x11, 0x03);
    CAR(0x80, 0xBF, 0x18, 0x00, 0x08);
    CAR(0x80, 0xBF, 0x19, 0x07, 0x55);
    CAR(0x80, 0xFF, 0x24, 0x06, 0x00, ' ', '4', '2', '0', ' ', 'K', 'M');
    CAR(0x80, 0xBF, 0x13, 0x01, 0x00);
    CAR(0xD0, 0xBF, 0x5B, 0x03);
    BUTTON(0xF0, 0x3B, 0x49, 0x82);
    events_action("EVT CLOCK result=sent at=2026-11-26T19:46");
    nothing();

    /* HELLO, then PROTOCOL.md's example. */
    events_start();
    dump();
    nothing();
    CAR(0x80, 0xBF, 0x18, 0x00, 0x08);  /* the same: no event */
    nothing();
    events_rgb(1);
    expect("EVT RGB source=rpi");
    events_pdc(PDC_ON);
    expect("EVT PDC state=on fl=- flc=- frc=- fr=- rl=- rlc=- rrc=- rr=-");
    BUTTON(0xF0, 0x3B, 0x49, 0x82);
    expect("EVT BTN name=knob_right phase=press steps=2");
    CAR(0x80, 0xBF, 0x13, 0x00, 0x10);
    expect("EVT SENSORS handbrake=off reverse=on");
    events_pdc(PDC_ASKING);
    expect("EVT PDC state=asking fl=- flc=- frc=- fr=- rl=- rlc=- rrc=- rr=-");
    CAR(0x60, 0x3F, 0xA0, 0x00, 62, 90, 48, 51, 255, 255, 255, 255, 0x01);
    expect("EVT PDC state=asking fl=255 flc=255 frc=255 fr=255 rl=62 rlc=48 rrc=51 rr=90");
    events_action("EVT CLOCK result=sent at=2026-11-26T19:46");
    expect("EVT CLOCK result=sent at=2026-11-26T19:46");
    nothing();

    /* PDC: the distances go with the asking, and are not taken without it. */
    events_pdc(PDC_ON);
    expect("EVT PDC state=on fl=- flc=- frc=- fr=- rl=- rlc=- rrc=- rr=-");
    CAR(0x60, 0x3F, 0xA0, 0x00, 62, 90, 48, 51, 255, 255, 255, 255, 0x01);
    nothing();

    /* Ignition, temperatures, lights. */
    CAR(0x80, 0xBF, 0x11, 0x00);
    expect("EVT IGN state=off");
    CAR(0x80, 0xBF, 0x11, 0x01);
    expect("EVT IGN state=acc");
    CAR(0x80, 0xBF, 0x11, 0x07);
    expect("EVT IGN state=start");
    CAR(0x80, 0xBF, 0x19, 0xF9, 0x00);
    expect("EVT TEMP outside=-7 coolant=0");
    CAR(0xD0, 0xBF, 0x5B, 0x04);
    expect("EVT LIGHTS parking=off low=off high=on");

    /* The on-board computer's text. */
    CAR(0x80, 0xFF, 0x24, 0x04, 0x00, '1', '3', '.', '2');
    expect("EVT OBC range=420 consumption=132");
    CAR(0x80, 0xFF, 0x24, 0x04, 0x00, '1', '3', '.', '2', ' ', 'l', '/', '1', '0', '0');
    nothing();
    CAR(0x80, 0xFF, 0x24, 0x04, 0x00, ' ', '8', '.', '5', ' ', 'L', '/', '1', '0', '0', 0x00);
    expect("EVT OBC range=420 consumption=85");
    CAR(0x80, 0xFF, 0x24, 0x04, 0x00, '-', '-', '.', '-');
    expect("EVT OBC range=420 consumption=-");
    CAR(0x80, 0xFF, 0x24, 0x04, 0x00, '7');
    expect("EVT OBC range=420 consumption=70");
    CAR(0x80, 0xFF, 0x24, 0x04, 0x00, '6', '.', '5', ' ', 'M', 'P', 'G');
    expect("EVT OBC range=420 consumption=-");
    CAR(0x80, 0xFF, 0x24, 0x04, 0x00, '6', '.', '5');
    expect("EVT OBC range=420 consumption=65");
    CAR(0x80, 0xFF, 0x24, 0x04, 0x00, '6', '.', '2', '5');
    expect("EVT OBC range=420 consumption=-");
    CAR(0x80, 0xFF, 0x24, 0x06, 0x00, ' ', '4', '7', '3', 'K', 'M');
    expect("EVT OBC range=473 consumption=-");
    CAR(0x80, 0xFF, 0x24, 0x06, 0x00, '3', '0', '0', ' ', 'M', 'L', 'S');
    expect("EVT OBC range=- consumption=-");

    /* The app buttons, by their names in NavBridge App. */
    BUTTON(0xF0, 0x68, 0x48, 0x11);
    expect("EVT BTN name=preset_1 phase=press steps=1");
    BUTTON(0xF0, 0x68, 0x48, 0x51);
    expect("EVT BTN name=preset_1 phase=hold steps=1");
    BUTTON(0xF0, 0x68, 0x48, 0x91);
    expect("EVT BTN name=preset_1 phase=release steps=1");
    const struct { uint8_t code; const char *name; } panel[] = {
        { 0x01, "preset_2" }, { 0x12, "preset_3" }, { 0x02, "preset_4" }, { 0x13, "preset_5" },
        { 0x03, "preset_6" }, { 0x00, "next" }, { 0x10, "previous" }, { 0x34, "menu" },
        { 0x07, "clock" }, { 0x14, "tape_direction" }, { 0x05, "knob_press" },
    };
    for (unsigned i = 0; i < sizeof panel / sizeof panel[0]; i++) {
        char line[64];
        BUTTON(0xF0, 0xFF, 0x48, panel[i].code);
        snprintf(line, sizeof line, "EVT BTN name=%s phase=press steps=1", panel[i].name);
        expect(line);
    }
    BUTTON(0xF0, 0x3B, 0x49, 0x01);
    expect("EVT BTN name=knob_left phase=press steps=1");
    BUTTON(0xF0, 0x3B, 0x49, 0x00);
    BUTTON(0xF0, 0xFF, 0x48, 0x08);  /* telephone: the board's */
    FRAME(0, 0, 0xF0, 0x68, 0x48, 0x11);  /* not the app's */
    nothing();
    BUTTON(0x50, 0x68, 0x3B, 0x01);
    expect("EVT BTN name=wheel_next phase=press steps=1");
    BUTTON(0x50, 0x68, 0x3B, 0x11);
    expect("EVT BTN name=wheel_next phase=hold steps=1");
    BUTTON(0x50, 0x68, 0x3B, 0x21);
    expect("EVT BTN name=wheel_next phase=release steps=1");
    BUTTON(0x50, 0x68, 0x3B, 0x08);
    expect("EVT BTN name=wheel_previous phase=press steps=1");
    BUTTON(0x50, 0xC8, 0x3B, 0x80);
    expect("EVT BTN name=wheel_send_end phase=press steps=1");
    BUTTON(0x50, 0xFF, 0x3B, 0x40);
    expect("EVT BTN name=wheel_rt phase=press steps=1");
    BUTTON(0x50, 0xFF, 0x3B, 0x02);
    nothing();

    /* The radio's requests to the emulated CD changer. */
    const struct { uint8_t cmd, arg; const char *name; } radio[] = {
        { 0x03, 0x00, "play" }, { 0x02, 0x00, "pause" }, { 0x01, 0x00, "stop" },
        { 0x0A, 0x00, "next" }, { 0x0A, 0x01, "previous" }, { 0x04, 0x00, "seek_back" },
        { 0x04, 0x01, "seek_forward" },
    };
    for (unsigned i = 0; i < sizeof radio / sizeof radio[0]; i++) {
        char line[64];
        RADIO(0x68, 0x18, 0x38, radio[i].cmd, radio[i].arg);
        snprintf(line, sizeof line, "EVT CHANGER_CMD cmd=%s", radio[i].name);
        expect(line);
    }
    RADIO(0x68, 0x18, 0x38, 0x00, 0x00);
    CAR(0x68, 0x18, 0x38, 0x03, 0x00);  /* the emulator is not answering */
    nothing();

    /* USB full: a state topic waits, and only its latest value goes out. */
    room = 0;
    CAR(0x80, 0xBF, 0x18, 0x05, 0x08);
    CAR(0x80, 0xBF, 0x18, 0x0A, 0x08);
    nothing();
    room = 1000;
    expect("EVT SPEED kmh=20 rpm=800");
    nothing();

    /* State topics go before the queued actions. */
    room = 1;
    BUTTON(0xF0, 0x68, 0x48, 0x11);
    CAR(0x80, 0xBF, 0x18, 0x0F, 0x08);
    expect("EVT SPEED kmh=30 rpm=800");
    nothing();
    room = 1000;
    expect("EVT BTN name=preset_1 phase=press steps=1");

    /* A full queue drops the newest actions, and counts them. */
    room = 0;
    for (unsigned i = 0; i < 20; i++) {
        char line[32];
        snprintf(line, sizeof line, "EVT TEST n=%u", i);
        events_action(line);
    }
    nothing();
    assert(events_dropped() == 4);
    room = 1000;
    for (unsigned i = 0; i < 16; i++) {
        char line[32];
        snprintf(line, sizeof line, "EVT TEST n=%u", i);
        expect(line);
    }
    nothing();

    /* STATE: every topic again. */
    CAR(0x80, 0xBF, 0x18, 0x00, 0x08);
    CAR(0x80, 0xBF, 0x11, 0x03);
    CAR(0x80, 0xBF, 0x19, 0x07, 0x55);
    CAR(0x80, 0xFF, 0x24, 0x06, 0x00, '4', '2', '0');
    CAR(0x80, 0xBF, 0x13, 0x01, 0x00);
    CAR(0xD0, 0xBF, 0x5B, 0x03);
    events_pdc(PDC_OFF);
    events_rgb(0);
    events_poll(usb_write);
    lines = taken = 0;
    nothing();
    events_resend();
    dump();

    /* The session over: nothing; a new HELLO gets the state as it is now. */
    events_stop();
    CAR(0x80, 0xBF, 0x18, 0x1E, 0x08);
    BUTTON(0xF0, 0x68, 0x48, 0x11);
    events_resend();
    nothing();
    events_start();
    expect("EVT IGN state=on");
    expect("EVT SPEED kmh=60 rpm=800");

    printf("Event tests passed\n");
    return 0;
}
