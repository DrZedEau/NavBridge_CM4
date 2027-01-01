/* SPDX-License-Identifier: GPL-2.0-only
 *
 * What the I-Bus frames say, for the Pi (protocol.md): the car's readings, the app buttons
 * and the radio's requests to its CD changer, read as NavBridge App read them from the
 * frames before. No hardware access, so it can be tested on a PC.
 */
#ifndef VEHICLE_H
#define VEHICLE_H

#include <stdint.h>

#define VEHICLE_UNKNOWN INT16_MIN  /* not heard yet, or not shown by the car */

enum { VEHICLE_IGN_OFF, VEHICLE_IGN_ACC, VEHICLE_IGN_ON, VEHICLE_IGN_START };

/* The readings vehicle_frame changed, one bit per event topic. */
#define VEHICLE_IGN     (1u << 0)
#define VEHICLE_SPEED   (1u << 1)
#define VEHICLE_TEMP    (1u << 2)
#define VEHICLE_OBC     (1u << 3)
#define VEHICLE_SENSORS (1u << 4)
#define VEHICLE_LIGHTS  (1u << 5)
#define VEHICLE_PDC     (1u << 6)

typedef struct {
    int16_t ign;                 /* VEHICLE_IGN_... */
    int16_t kmh, rpm;
    int16_t outside, coolant;    /* °C */
    int16_t range, consumption;  /* km, 0.1 L/100 km */
    int16_t handbrake, reverse;  /* 0 or 1 */
    int16_t parking, low, high;  /* 0 or 1 */
    /* The cluster's warnings, 0 or 1, for the CD changer menu: they make no event. */
    int16_t oil_pressure, gearbox;
    int16_t oil_level, engine;   /* only the newer clusters, with the long frame */
    int16_t pdc[8];              /* cm, front then rear: left, centre left, centre right, right */
} vehicle_t;

void vehicle_init(vehicle_t *v);  /* everything unknown */
uint32_t vehicle_frame(vehicle_t *v, const uint8_t *frame, uint32_t len);

typedef enum { BUTTON_PRESS, BUTTON_HOLD, BUTTON_RELEASE } button_phase_t;

/* An app button (the frames of ibus_app_button): its name in NavBridge App's
 * [ibus.buttons], its phase, and the knob's detents (1 for a button). 0 for other frames. */
int vehicle_button(const uint8_t *frame, uint32_t len, const char **name,
                   button_phase_t *phase, uint8_t *steps);

/* The radio's request to the CD changer, 68 05 18 38 cc aa: "play", "pause", "stop",
 * "next", "previous", "seek_back" or "seek_forward"; 0 for anything else. */
const char *vehicle_changer_cmd(const uint8_t *frame, uint32_t len);

#endif
