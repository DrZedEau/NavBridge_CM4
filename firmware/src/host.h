/* SPDX-License-Identifier: GPL-2.0-only
 *
 * The USB link with the Raspberry Pi: protocol 1, see PROTOCOL.md.
 *
 * Text lines. The Pi sends commands (HELLO, RGB, PDC, TIME, MENU, ...); each gets one
 * reply, OK or ERR, in order. After HELLO the MCU also sends events (events.h): the car's
 * state by name, the app buttons, the CD changer menu's requests. After IBUS MONITOR ON,
 * every I-Bus frame as a DBG line. VERSION and DFU keep their protocol 0 replies.
 *
 * A reply USB has no room for waits, and the next command is only read once it is out.
 * PDC, MENU and IBUS MONITOR are the session's: off at HELLO and when the port closes.
 */
#ifndef HOST_H
#define HOST_H

#include <stdint.h>

void host_poll(void);
void host_report_frame(uint32_t bus, const uint8_t *frame, uint32_t len);  /* DBG lines */
int host_menu_event(const char *line);  /* 0 until it can be sent */

#endif
