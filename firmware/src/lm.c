/* SPDX-License-Identifier: GPL-2.0-only
 *
 * Battery voltage and oil temperature from the light module (see lm.h).
 *
 * The answers' layout and the two conversions are those the BlueBus project found:
 * https://github.com/tedsalmon/BlueBus
 */
#include "lm.h"
#include "config.h"
#include "vehicle.h"

#define DIA_ADDR     0x3Fu  /* diagnosis */
#define LM_ADDR      0xD0u
#define ASK_IDENTITY 0x00u
#define ASK_STATUS   0x0Bu  /* its inputs and outputs: only read, nothing is switched */
#define ANSWER       0xA0u

/* The answers are told apart by their length (whole frames). */
#define IDENTITY_LEN   17u
#define STATUS_LEN     37u
#define STATUS_E38_LEN 27u  /* the first light module of the E38 */

/* The identity's diagnosis index: only the LCM has the oil temperature. The LSZ of the E46
 * and Z4 (0x20 and up) does not, nor does the E38's first module (below 0x10). */
#define INDEX_LCM    0x10
#define INDEX_LCM_IV 0x14  /* the last LCM: another scale for the oil sensor */

static int (*send_frame)(const uint8_t *frame, uint32_t len);
static enum { IDLE, IDENTITY, STATUS } step;
static uint32_t asked_ms;
static int16_t diagnosis_index, battery, oil;

void lm_init(int (*send)(const uint8_t *frame, uint32_t len))
{
    send_frame = send;
    step = IDLE;
    diagnosis_index = battery = oil = VEHICLE_UNKNOWN;
}

static void ask(int next, uint32_t now_ms)
{
    const uint8_t what = next == IDENTITY ? ASK_IDENTITY : ASK_STATUS;
    const uint8_t question[] = {
        DIA_ADDR, 0x03, LM_ADDR, what, (uint8_t)(DIA_ADDR ^ 0x03u ^ LM_ADDR ^ what)
    };
    step = next;
    asked_ms = now_ms;
    (void)send_frame(question, sizeof question);  /* refused: as if no answer came */
}

void lm_ask(uint32_t now_ms)
{
    if (step != IDLE) {
        return;
    }
    battery = oil = VEHICLE_UNKNOWN;
    ask(diagnosis_index == VEHICLE_UNKNOWN ? IDENTITY : STATUS, now_ms);
}

/* The sensor's 16 bits follow the temperature's exponential:
 *   67.2529 * ln(n * 0.00005) + 310, or + 510 for the last LCM
 * which is 46.6161 * log2(n) - 356 (or - 156). The logarithm is in 1/256. */
static int16_t oil_temperature(uint32_t n)
{
    if (n == 0u) {
        return VEHICLE_UNKNOWN;
    }
    int32_t log2 = 15 * 256;
    while (n < 0x8000u) {
        n <<= 1;
        log2 -= 256;
    }
    for (int32_t bit = 128; bit != 0; bit >>= 1) {
        n = (n * n) >> 15;
        if (n >= 0x10000u) {
            n >>= 1;
            log2 += bit;
        }
    }
    const int32_t offset = diagnosis_index == INDEX_LCM_IV ? 156 : 356;
    const int32_t t = ((log2 * 11934 + 0x8000) >> 16) - offset;
    return t < -40 || t > 200 ? VEHICLE_UNKNOWN : (int16_t)t;  /* no sensor */
}

void lm_frame(const uint8_t *frame, uint32_t len, uint32_t now_ms)
{
    if (step == IDLE || len < 5u || frame[0] != LM_ADDR || frame[2] != DIA_ADDR || frame[3] != ANSWER) {
        return;
    }
    if (step == IDENTITY && len == IDENTITY_LEN) {
        diagnosis_index = frame[10];
        ask(STATUS, now_ms);
    } else if (step == STATUS && (len == STATUS_LEN || len == STATUS_E38_LEN)) {
        battery = (int16_t)(frame[len == STATUS_LEN ? 13 : 10] * 100 / 136);
        if (len == STATUS_LEN && diagnosis_index >= INDEX_LCM && diagnosis_index <= INDEX_LCM_IV) {
            oil = oil_temperature(frame[23] + 255u * frame[24]);
        }
        step = IDLE;
    }
}

void lm_poll(uint32_t now_ms)
{
    if (step == IDLE || now_ms - asked_ms < LM_TIMEOUT_MS) {
        return;
    }
    if (step == IDENTITY) {
        ask(STATUS, now_ms);  /* the battery can do without */
    } else {
        step = IDLE;
    }
}

int lm_busy(void)
{
    return step != IDLE;
}

int16_t lm_battery(void)
{
    return battery;
}

int16_t lm_oil(void)
{
    return oil;
}
