/* SPDX-License-Identifier: GPL-2.0-only
 *
 * CD changer emulator (see cdchanger.h). The frames and status values are those of the
 * CM5 NavBridge firmware's CdcEmulator, which worked in the car.
 */
#include "cdchanger.h"
#include "config.h"
#include "ibus_msg.h"

#define CDC_ADDR    0x18u

#define MSG_DEVICE_STATUS_REQUEST 0x01u  /* 68 03 18 01: is a CD changer there? */
#define MSG_DEVICE_STATUS         0x02u  /* 18 04 FF 02 xx: 01 just powered on, 00 ready */
#define MSG_CDC_REQUEST           0x38u  /* 68 05 18 38 cc aa: command, argument */
#define MSG_CDC_STATUS            0x39u  /* 18 0A 68 39 ...: status */

enum { STOPPED, PAUSED, PLAYING };

static int (*send_frame)(const uint8_t *frame, uint32_t len);
static cdchanger_state_t state;
static uint32_t wait_since_ms;  /* first valid frame, then first radio poll if heard */
static uint8_t poll_seen;
static uint8_t playback;

/* frame: source .. last data byte, frame[1] = length; the checksum is added here. */
static void send(uint8_t *frame)
{
    const uint32_t len = frame[1] + 2u;
    uint8_t sum = 0;
    for (uint32_t i = 0; i < len - 1u; i++) {
        sum ^= frame[i];
    }
    frame[len - 1u] = sum;
    (void)send_frame(frame, len);
}

static void send_device_status(uint8_t value)
{
    uint8_t f[6] = { CDC_ADDR, 0x04, IBUS_ADDR_LOC, MSG_DEVICE_STATUS, value };
    send(f);
}

/* 18 0A 68 39 ss aa 00 01 00 01 01: state, audio state, no error, disc 1 present, disc 1,
 * track 1 (BCD). */
static void send_status_values(uint8_t status, uint8_t audio)
{
    uint8_t f[12] = { CDC_ADDR, 0x0A, IBUS_ADDR_RAD, MSG_CDC_STATUS, status, audio,
                      0x00, 0x01, 0x00, 0x01, 0x01 };
    send(f);
}

static void send_status(void)
{
    switch (playback) {
    case PLAYING:
        send_status_values(0x02, 0x09);  /* playing, audio on: the radio plays the input */
        break;
    case PAUSED:
        send_status_values(0x01, 0x02);
        break;
    default:
        send_status_values(0x00, 0x02);
        break;
    }
}

static void request(uint8_t command, uint8_t argument)
{
    switch (command) {
    case 0x01:  /* stop */
        playback = STOPPED;
        break;
    case 0x02:  /* pause */
        playback = PAUSED;
        break;
    case 0x03:  /* play */
    case 0x06:  /* select disc: only disc 1 */
    case 0x0A:  /* next / previous track: only track 1 */
        playback = PLAYING;
        break;
    case 0x04:  /* seek: 00 back, 01 forward */
        if (playback == PLAYING) {
            send_status_values(argument == 0x00 ? 0x04 : 0x03, 0x09);
            return;
        }
        break;
    default:    /* 00 status, 05 alternate track change, 0C ID3, unknown: just answer */
        break;
    }
    send_status();
}

void cdchanger_init(int (*send_fn)(const uint8_t *frame, uint32_t len))
{
    send_frame = send_fn;
    state = CDCHANGER_OFF;
    playback = STOPPED;
    poll_seen = 0;
}

void cdchanger_frame(const uint8_t *f, uint32_t len, uint32_t now_ms)
{
    if (!CDCHANGER_EMULATOR || state == CDCHANGER_REAL) {
        return;
    }
    if (f[0] == CDC_ADDR) {
        /* Our own echoes are filtered by the driver. Yield for this entire wake cycle. */
        state = CDCHANGER_REAL;
        playback = STOPPED;
        return;
    }
    if (state == CDCHANGER_OFF) {
        /* A valid frame means the car is awake, even before the key is turned.
         * A silent bus or a USB-only bench must never trigger an announcement. */
        state = CDCHANGER_WAITING;
        wait_since_ms = now_ms;
    }
    if (f[0] != IBUS_ADDR_RAD || f[2] != CDC_ADDR || ibus_data_len(len) < 1u) {
        return;
    }
    const uint8_t msg = f[3];
    if (msg == MSG_DEVICE_STATUS_REQUEST) {
        if (state == CDCHANGER_ACTIVE) {
            send_device_status(0x00);
            send_status();
        } else if (!poll_seen) {
            poll_seen = 1;
            wait_since_ms = now_ms;
        }
    } else if (msg == MSG_CDC_REQUEST && state == CDCHANGER_ACTIVE && ibus_data_len(len) >= 3u) {
        request(f[4], f[5]);
    }
}

int cdchanger_playing(void)
{
    return state == CDCHANGER_ACTIVE && playback == PLAYING;
}

void cdchanger_poll(uint32_t now_ms)
{
    if (state != CDCHANGER_WAITING) {
        return;
    }
    /* A poll just before the listening deadline still gets the full answer window. */
    const uint32_t wait_ms = poll_seen ? CDCHANGER_ANSWER_MS : CDCHANGER_LISTEN_MS;
    if (now_ms - wait_since_ms >= wait_ms) {
        state = CDCHANGER_ACTIVE;
        send_device_status(0x01);  /* "just powered on": invite the radio to poll */
    }
}

cdchanger_state_t cdchanger_state(void)
{
    return state;
}
