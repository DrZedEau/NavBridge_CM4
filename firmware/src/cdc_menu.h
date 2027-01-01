/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef CDC_MENU_H
#define CDC_MENU_H

#include "vehicle.h"
#include <stdint.h>

/* All calls run in the main loop. Display frames go only to the navigation module.
 * Both send functions return zero on backpressure. readings: the car's, which the IBUS
 * pages show as they change. Those under Request come from lm.h. */
void cdc_menu_init(int (*display)(const uint8_t *, uint32_t),
                   int (*event)(const char *), void (*show_pi)(void),
                   const vehicle_t *readings);
void cdc_menu_source(int pi_shown, int cm_on);
/* Returns 1 when the menu owns this frame and the bridge should keep it local. */
int cdc_menu_frame(uint32_t bus, const uint8_t *frame, uint32_t len, uint32_t now);
void cdc_menu_poll(uint32_t now);

/* The Pi opts in on each USB session. Values are confirmed by the Pi. */
void cdc_menu_host(int enabled);
int cdc_menu_value(const char *arg, uint32_t now);

#endif
