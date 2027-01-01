/* SPDX-License-Identifier: GPL-2.0-only
 *
 * The light module (LCM or LSZ) measures the battery voltage and, on some cars, the engine's
 * oil temperature. It gives them only in its answer to a diagnosis request, sent here when
 * the driver asks for it in the CD changer menu, and never on its own. No hardware access,
 * so it can be tested on a PC.
 */
#ifndef LM_H
#define LM_H

#include <stdint.h>

void lm_init(int (*send)(const uint8_t *frame, uint32_t len));
void lm_ask(uint32_t now_ms);  /* does nothing while a request is under way */
void lm_frame(const uint8_t *frame, uint32_t len, uint32_t now_ms);  /* every I-Bus frame */
void lm_poll(uint32_t now_ms);

/* A request is under way. After it, the two readings are those of the answer:
 * VEHICLE_UNKNOWN if none came, or if the module does not have that one. */
int lm_busy(void);
int16_t lm_battery(void);  /* 0.1 V */
int16_t lm_oil(void);      /* degrees C */

#endif
