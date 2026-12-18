/* SPDX-License-Identifier: GPL-2.0-only
 *
 * Changer discovery and radio control with no dependency on the Pi or KL-15.
 */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "cdchanger.h"
#include "config.h"

static unsigned announcements, ready, reports;
static uint8_t last_status;

static int capture(const uint8_t *f, uint32_t len)
{
    uint8_t checksum = 0;
    for (uint32_t i = 0; i < len; i++) checksum ^= f[i];
    assert(checksum == 0 && f[0] == 0x18 && len == f[1] + 2u);
    if (f[3] == 0x02) {
        assert(len == 6 && f[2] == 0xFF && f[4] <= 1);
        if (f[4]) announcements++;
        else ready++;
    } else {
        assert(len == 12 && f[2] == 0x68 && f[3] == 0x39);
        last_status = f[4];
        reports++;
    }
    return 1;
}

static void reset(void)
{
    announcements = ready = reports = 0;
    cdchanger_init(capture);
    assert(cdchanger_state() == CDCHANGER_OFF && !cdchanger_playing());
}

/* Build a valid frame from the source, destination and message bytes. */
static void receive(uint32_t now, const uint8_t *bytes, uint32_t n)
{
    uint8_t f[16] = { bytes[0], (uint8_t)n, bytes[1] };
    assert(n >= 3 && n + 2 <= sizeof f);
    memcpy(f + 3, bytes + 2, n - 2);
    for (uint32_t i = 0; i <= n; i++) f[n + 1] ^= f[i];
    cdchanger_frame(f, n + 2, now);
}

#define FRAME(now, ...) do { \
    const uint8_t bytes[] = { __VA_ARGS__ }; \
    receive(now, bytes, sizeof bytes); \
} while (0)

static void radio_poll(uint32_t now)
{
    FRAME(now, 0x68, 0x18, 0x01);
}

int main(void)
{
    reset();
    cdchanger_poll(60000);
    assert(!announcements && cdchanger_state() == CDCHANGER_OFF);

    /* A radio poll can be the first frame. Repeated polls do not extend the wait. */
    uint32_t now = 60001;
    radio_poll(now);
    radio_poll(now + 50);
    cdchanger_poll(now + CDCHANGER_ANSWER_MS - 1);
    assert(cdchanger_state() == CDCHANGER_WAITING && !announcements && !ready && !reports);
    now += CDCHANGER_ANSWER_MS;
    cdchanger_poll(now);
    assert(announcements == 1 && cdchanger_state() == CDCHANGER_ACTIVE);
    radio_poll(++now);
    assert(ready == 1 && reports == 1 && last_status == 0);
    FRAME(++now, 0x68, 0x18, 0x38, 3, 0);
    assert(cdchanger_playing() && reports == 2 && last_status == 2);

    /* Key transitions neither restart discovery nor stop playback. */
    FRAME(++now, 0x80, 0xBF, 0x11, 1);
    FRAME(++now, 0x80, 0xBF, 0x11, 3);
    FRAME(++now, 0x80, 0xBF, 0x11, 0);
    cdchanger_poll(now += CDCHANGER_LISTEN_MS);
    assert(cdchanger_playing() && announcements == 1 && reports == 2);
    radio_poll(++now);
    assert(ready == 2 && reports == 3 && last_status == 2);
    FRAME(++now, 0x68, 0x18, 0x38, 1, 0);
    assert(!cdchanger_playing() && reports == 4 && last_status == 0);

    /* A late real changer takes over until reset, even across ignition cycles. */
    FRAME(++now, 0x18, 0xFF, 0x02, 1);
    FRAME(++now, 0x80, 0xBF, 0x11, 3);
    radio_poll(++now);
    cdchanger_poll(now + CDCHANGER_LISTEN_MS);
    assert(cdchanger_state() == CDCHANGER_REAL && announcements == 1 && ready == 2 && reports == 4);

    /* If the real changer speaks first the emulator never transmits. */
    reset();
    FRAME(0, 0x18, 0xFF, 0x02, 1);
    radio_poll(1);
    cdchanger_poll(CDCHANGER_LISTEN_MS + 1);
    assert(cdchanger_state() == CDCHANGER_REAL && !announcements && !ready && !reports);

    /* A poll at the end of the fallback window must still allow a real reply. */
    reset();
    FRAME(0, 0x3B, 0x68, 0x45, 0);
    now = CDCHANGER_LISTEN_MS - 1;
    radio_poll(now);
    cdchanger_poll(now + 1);
    assert(!announcements && cdchanger_state() == CDCHANGER_WAITING);
    FRAME(now + CDCHANGER_ANSWER_MS - 1, 0x18, 0xFF, 0x02, 0);
    cdchanger_poll(now + CDCHANGER_ANSWER_MS);
    assert(!announcements && cdchanger_state() == CDCHANGER_REAL);

    /* With no radio poll, measure from first activity, including across tick wrap. */
    reset();
    now = UINT32_MAX - 100;
    FRAME(now, 0x3B, 0x18, 0x01);  /* another module cannot shorten discovery */
    cdchanger_poll(now + CDCHANGER_LISTEN_MS - 1);
    assert(cdchanger_state() == CDCHANGER_WAITING && !announcements);
    cdchanger_poll(now + CDCHANGER_LISTEN_MS);
    cdchanger_poll(now + 2 * CDCHANGER_LISTEN_MS);
    assert(cdchanger_state() == CDCHANGER_ACTIVE && announcements == 1 && !ready && !reports);
    puts("CD changer tests passed");
    return 0;
}
