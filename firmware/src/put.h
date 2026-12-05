/* SPDX-License-Identifier: GPL-2.0-only
 *
 * Text for the USB lines: each writes at p and returns the end, with no terminating NUL.
 */
#ifndef PUT_H
#define PUT_H

#include <stdint.h>

static inline char *put_str(char *p, const char *s)
{
    while (*s != '\0') {
        *p++ = *s++;
    }
    return p;
}

static inline char *put_u32(char *p, uint32_t value)
{
    char tmp[10];
    uint32_t n = 0;
    do {
        tmp[n++] = (char)('0' + value % 10u);
        value /= 10u;
    } while (value != 0u);
    while (n != 0u) {
        *p++ = tmp[--n];
    }
    return p;
}

static inline char *put_i32(char *p, int32_t value)
{
    if (value < 0) {
        *p++ = '-';
        return put_u32(p, 0u - (uint32_t)value);
    }
    return put_u32(p, (uint32_t)value);
}

static inline char *put_hex8(char *p, uint8_t value)
{
    static const char digits[] = "0123456789ABCDEF";
    *p++ = digits[value >> 4];
    *p++ = digits[value & 0x0Fu];
    return p;
}

#endif
