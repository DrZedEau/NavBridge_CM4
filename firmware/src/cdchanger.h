/* SPDX-License-Identifier: GPL-2.0-only
 *
 * CD changer emulator. The radio's CD changer input is where the Pi's line output goes, and
 * the radio only plays that input (CD mode, chosen with MODE) when a CD changer answers on
 * the I-Bus at address 18. This answers as one: always disc 1, track 1, as the CM5
 * NavBridge firmware did. The radio's play, pause, stop, track and seek requests
 * (68 05 18 38 ..) reach the app as EVT CHANGER_CMD (events.h). Only the radio's requests
 * count: other modules' frames to address 18 are ignored.
 *
 * The first valid frame on either I-Bus starts discovery, independently of ignition
 * and Pi power. Wait for a real changer before announcing: CDCHANGER_ANSWER_MS after
 * the radio's first poll (68 03 18 01), or CDCHANGER_LISTEN_MS if there is no poll.
 * Any received frame from address 18 disables emulation until the MCU restarts.
 *
 * No hardware access, so it can be tested on a PC: frames go out through the function given
 * to cdchanger_init.
 */
#ifndef CDCHANGER_H
#define CDCHANGER_H

#include <stdint.h>

typedef enum {
    CDCHANGER_OFF,      /* disabled or no I-Bus traffic yet */
    CDCHANGER_WAITING,  /* listening for a real changer */
    CDCHANGER_ACTIVE,   /* answering the radio as its CD changer */
    CDCHANGER_REAL,     /* a real CD changer was heard: never active until the MCU restarts */
} cdchanger_state_t;

/* send: queue a complete frame (checksum included); returns 0 if it could not. */
void cdchanger_init(int (*send)(const uint8_t *frame, uint32_t len));

/* Every valid frame heard, from either bus. */
void cdchanger_frame(const uint8_t *frame, uint32_t len, uint32_t now_ms);

/* From the main loop. */
void cdchanger_poll(uint32_t now_ms);

cdchanger_state_t cdchanger_state(void);

/* Active, and the radio's last request was play, a disc or a track: not stopped or paused.
 * The CD changer menu (cdc_menu.h) shows only then. */
int cdchanger_playing(void);

#endif
