/* SPDX-License-Identifier: GPL-2.0-only
 *
 * NavBridge CM4 MCU firmware (STM32C071KBT6).
 *
 * - I-Bus bridge between LIN1 (car) and LIN2 (navigation module), with screen-specific
 *   routing for the app buttons (buttons.h) and factory radio index (cdc_menu.h).
 * - What the frames say goes to the Raspberry Pi over USB CDC, by name (protocol.md).
 * - Ignition on (KL-15) turns the Raspberry Pi's 5 V buck on; it turns off once the CM
 *   3.3 V rail goes away or both I-Buses go quiet for the sleep timeout.
 * - The telephone button toggles the display between the navigation module and the Pi;
 *   AM, FM, MODE, radio BM, INFO, TONE and SELECT bring the navigation picture back.
 * - CSYNC for the ADV7125, from the DPI HSYNC and VSYNC (TIM1).
 * - CD changer emulator while the I-Bus is awake, unless the car has a real changer, so
 *   that the radio's CD mode plays the Pi's audio.
 * - Over USB, the Pi can hand over to the bootloader to update this firmware.
 * - For the app: the car's clock from the Pi's time ("TIME ..."), and the PDC asked for its
 *   distances in reverse ("PDC ON").
 */
#include "board.h"
#include "buttons.h"
#include "carclock.h"
#include "cdc_menu.h"
#include "cdchanger.h"
#include "config.h"
#include "csync.h"
#include "events.h"
#include "hardware.h"
#include "host.h"
#include "ibus.h"
#include "ibus_msg.h"
#include "lm.h"
#include "pdc.h"
#include "power.h"
#include "usb_cdc.h"

static void on_ibus_frame(uint32_t bus, const uint8_t *frame, uint32_t len)
{
    /* The picture first (a GPIO), as it decides where the buttons go. */
    const int pi_before = hw_rgb() == RGB_RPI;
    const int pi_after = buttons_picture(frame, len, pi_before, power_cm_on());
    if (pi_after != pi_before) {
        hw_set_rgb(pi_after ? RGB_RPI : RGB_NAV);
    }

    cdc_menu_source(pi_after, power_cm_on());
    const uint32_t now = board_millis();
    const int menu_frame = cdc_menu_frame(bus, frame, len, now);

    /* Then forward: the other bus waits for it. While the Pi's picture is shown, the app
     * buttons are kept from the navigation module, for the app (buttons.h). */
    const int app_button = bus == IBUS_CAR && !menu_frame
                           && !buttons_to_nav(frame, len, pi_before, pi_after);
#if IBUS_FORWARD_CAR_TO_NAV
    if (bus == IBUS_CAR && !menu_frame && !app_button) {
        (void)ibus_send(IBUS_NAV, frame, len);
    }
#endif
#if IBUS_FORWARD_NAV_TO_CAR
    if (bus == IBUS_NAV && !menu_frame) {
        (void)ibus_send(IBUS_CAR, frame, len);
    }
#endif

    const int ignition = ibus_ignition(frame, len);
    if (ignition >= 0) {
        power_ignition((uint8_t)ignition, now);
        pdc_ignition((uint8_t)ignition);
    }
    cdchanger_frame(frame, len, now);
    pdc_frame(frame, len);
    lm_frame(frame, len, now);

    /* For the Pi: what the frame says (events.h), and the frame after IBUS MONITOR ON. */
    events_frame(frame, len, app_button, cdchanger_state() == CDCHANGER_ACTIVE);
    host_report_frame(bus, frame, len);
}

/* The CD changer emulator's frames: to the radio on the car side, and to the navigation
 * module as well, as a real changer's frames would be forwarded to it. */
static int cdchanger_send(const uint8_t *frame, uint32_t len)
{
    const int queued = ibus_send(IBUS_CAR, frame, len);
#if IBUS_FORWARD_CAR_TO_NAV
    (void)ibus_send(IBUS_NAV, frame, len);
#endif
    return queued;
}

/* The clock's, the PDC's and the light module's frames, on the car side only. */
static int car_send(const uint8_t *frame, uint32_t len)
{
    return ibus_send(IBUS_CAR, frame, len);
}

/* Leave the navigation transmit queue available for bridged traffic. One menu frame
 * at a time also bounds how much obsolete text can be queued when leaving CD mode. */
static int menu_display(const uint8_t *frame, uint32_t len)
{
    ibus_stats_t stats;
    ibus_get_stats(IBUS_NAV, &stats);
    return !stats.queued && ibus_send(IBUS_NAV, frame, len);
}

static void menu_show_pi(void)
{
    hw_set_rgb(RGB_RPI);
}

int main(void)
{
    /* Started by the bootloader (src/layout.h), which already checked the BOOT button. */
    board_early_init();
    hw_early_init();
    board_clock_init();
    board_init();
    csync_init();
    events_init();
    ibus_init(on_ibus_frame);
    cdchanger_init(cdchanger_send);
    cdc_menu_init(menu_display, host_menu_event, menu_show_pi, events_car());
    pdc_init(car_send);
    lm_init(car_send);
    carclock_init(car_send);
    power_init(board_millis());

    for (;;) {
        power_poll(board_millis());
        csync_poll();
        ibus_poll();
        cdchanger_poll(board_millis());
        cdc_menu_source(hw_rgb() == RGB_RPI, power_cm_on());
        cdc_menu_poll(board_millis());
        pdc_poll(board_millis());
        lm_poll(board_millis());
        host_poll();    /* commands from the Pi, and the car's clock when its minute comes */
        usb_cdc_poll();
        __WFI();        /* any interrupt, at least the 1 kHz tick, runs the loop again */
    }
}
