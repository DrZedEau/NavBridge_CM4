/* SPDX-License-Identifier: GPL-2.0-only
 *
 * Host test of the shutdown sequence. The mock sleep returns as if USB-C kept
 * the MCU powered. In the car the MCU normally loses power inside ibus_sleep.
 */
#include <assert.h>
#include <stdio.h>
#include "config.h"
#include "csync.h"
#include "hardware.h"
#include "ibus.h"
#include "ibus_msg.h"
#include "power.h"
#include "usb_cdc.h"

static int rail, buck, usb, sync_on, lin, busy, sleeps;
static rgb_source_t rgb;
static uint32_t idle;

int hw_cm_3v3_present(void) { return rail; }
int hw_buck_on(void) { return buck; }
void hw_set_rgb(rgb_source_t source) { rgb = source; }
void usb_cdc_connect(void) { usb = 1; }
void usb_cdc_disconnect(void) { usb = 0; }
void csync_enable(int on) { sync_on = on; }
int ibus_lin_on(void) { return lin; }
int ibus_busy(void) { return busy; }
uint32_t ibus_idle_ms(void) { return idle; }

void hw_set_buck(int on)
{
    if (!on) {
        assert(!usb && !sync_on && rgb == RGB_NAV);
    }
    buck = on;
}

void ibus_sleep(void)
{
    assert(lin && !busy && idle >= IBUS_SLEEP_TIMEOUT_MS);
    assert(!buck);
    sleeps++;
    idle = 0;
}

static void start(int cm_present)
{
    lin = 1;
    idle = busy = sleeps = buck = usb = sync_on = 0;
    rgb = RGB_NAV;
    rail = cm_present;
    power_init(0);
    power_ignition(IBUS_IGN_KL15, 0);
    power_poll(POWER_SENSE_DEBOUNCE_MS);
    assert(buck && power_cm_on() == rail && usb == rail && sync_on == rail);
    if (rail) rgb = RGB_RPI;
}

int main(void)
{
    /* No ignition-off frame and no falling edge on +3V3_SENSE. */
    start(1);
    idle = IBUS_SLEEP_TIMEOUT_MS - 1u;
    power_poll(idle);
    assert(buck && usb && sync_on && rgb == RGB_RPI && !sleeps);
    idle++;
    power_poll(idle);
    assert(!buck && sleeps == 1 && !power_cm_on() && !usb && !sync_on && rgb == RGB_NAV);

    /* A separate USB-C supply survived the cut. Recheck the rail before use. */
    uint32_t now = IBUS_SLEEP_TIMEOUT_MS + 500u;
    power_poll(now);
    assert(!usb && !sync_on);
    power_poll(now + POWER_SENSE_DEBOUNCE_MS);
    assert(usb && sync_on && !buck && rgb == RGB_NAV);

    /* Further attempts to sleep with the buck already off leave USB-C alone. */
    idle = IBUS_SLEEP_TIMEOUT_MS;
    power_poll(now + idle);
    assert(sleeps == 2 && !buck && usb && sync_on);

    /* A pending byte at the deadline defers the cut. Its reception restarts idle. */
    start(1);
    power_ignition(0, 100u);
    busy = 1;
    idle = IBUS_SLEEP_TIMEOUT_MS;
    power_poll(idle);
    assert(buck && usb && !sleeps);
    busy = 0;
    idle = 0;
    power_poll(IBUS_SLEEP_TIMEOUT_MS + 1u);
    assert(buck && !sleeps);
    idle = IBUS_SLEEP_TIMEOUT_MS;
    power_poll(2u * IBUS_SLEEP_TIMEOUT_MS + 1u);
    assert(!buck && sleeps == 1);

    /* Normal Pi shutdown while the car is still talking, then parked sleep. */
    start(1);
    rail = 0;
    now = 1000u;
    power_poll(now);
    now += POWER_SENSE_DEBOUNCE_MS;
    power_poll(now);
    assert(buck && !usb && !sync_on && rgb == RGB_NAV);
    now += POWER_BUCK_OFF_DELAY_MS;
    power_poll(now - 1u);
    assert(buck);
    power_poll(now);
    assert(!buck && !sleeps);
    idle = IBUS_SLEEP_TIMEOUT_MS;
    power_poll(now + idle);
    assert(sleeps == 1);

    /* A CM that never starts still gets its own timeout on an active bus. */
    start(0);
    power_poll(POWER_BUCK_START_TIMEOUT_MS);
    assert(!buck && !sleeps);

    /* USB-C only, no powered LIN transceivers. Keep the bench connection. */
    lin = 0;
    rail = 1;
    idle = IBUS_SLEEP_TIMEOUT_MS;
    power_init(0);
    power_poll(idle);
    assert(usb && sync_on && !sleeps);
    puts("Power tests passed");
    return 0;
}
