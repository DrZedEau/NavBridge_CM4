/* SPDX-License-Identifier: GPL-2.0-only
 *
 * The events the Pi gets over USB, from HELLO on (protocol.md):
 * - the state topics (IGN, SPEED, TEMP, OBC, SENSORS, LIGHTS, PDC, RGB, CHANGER), each sent
 *   whole when it changes. When USB has no room, a topic waits, and its latest value goes
 *   out once there is: values in between can be skipped, the last one is never lost;
 * - the action events (BTN, CHANGER_CMD, CLOCK), queued in order, and dropped and counted
 *   when the queue is full.
 * No hardware access, so it can be tested on a PC.
 */
#ifndef EVENTS_H
#define EVENTS_H

#include "vehicle.h"
#include <stdint.h>

void events_init(void);
void events_start(void);   /* HELLO: events on, and every state topic to send */
void events_stop(void);    /* the session is over: no events, the queue emptied */
void events_resend(void);  /* STATE: every state topic to send again */
int events_on(void);
const vehicle_t *events_car(void);  /* the car's readings, kept with or without a session */

/* Every I-Bus frame. app_button: the frame is the app's, as the Pi's picture is shown
 * (buttons.h); changer: the CD changer emulator is answering the radio. */
void events_frame(const uint8_t *frame, uint32_t len, int app_button, int changer);
void events_rgb(int pi_shown);
void events_pdc(int state);                   /* pdc_state_t */
void events_changer(int state, int playing);  /* cdchanger_state_t */
void events_action(const char *line);         /* an action event, "EVT ..." */

/* Writes what waits, in order, while write takes it: write returns 0 when USB is full. */
void events_poll(int (*write)(const char *line, uint32_t len));
uint32_t events_dropped(void);

#endif
