/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * Console formatting. Freestanding: no libc, no floating point.
 */

#include <stdarg.h>

#include <hal/hal.h>

static void putc_raw(char c)
{
    if (c == '\n') {
        hal_console_putc('\r');
    }
    hal_console_putc(c);
}

static int put_unsigned(uint64_t v, unsigned base, bool upper, int width, bool zero_pad, bool alt)
{
    static const char lower_digits[] = "0123456789abcdef";
    static const char upper_digits[] = "0123456789ABCDEF";
    const char *digits = upper ? upper_digits : lower_digits;
    char buf[32];
    int n = 0;
    do {
        buf[n++] = digits[v % base];
        v /= base;
    } while (v != 0 && n < (int)sizeof(buf));
    int written = 0;
    if (alt && base == 16) {
        putc_raw('0');
        putc_raw(upper ? 'X' : 'x');
        written += 2;
    }
    int pad = width > n ? width - n : 0;
    for (int i = 0; i < pad; i++) {
        putc_raw(zero_pad ? '0' : ' ');
        written++;
    }
    while (n > 0) {
        putc_raw(buf[--n]);
        written++;
    }
    return written;
}

static int vprintf(const char *fmt, va_list ap)
{
    int written = 0;
    for (const char *p = fmt; *p != '\0'; p++) {
        if (*p != '%') {
            putc_raw(*p);
            written++;
            continue;
        }
        p++;
        if (*p == '\0') {
            break;
        }
        if (*p == '%') {
            putc_raw('%');
            written++;
            continue;
        }
        bool zero_pad = false;
        bool alt = false;
        int width = 0;
        int longs = 0; /* number of 'l' length modifiers */
        for (;; p++) {
            if (*p == '0' && width == 0) {
                zero_pad = true;
            } else if (*p == '#') {
                alt = true;
            } else if (*p >= '1' && *p <= '9') {
                width = width * 10 + (*p - '0');
            } else if (*p == 'l') {
                longs++;
            } else {
                break;
            }
        }
        switch (*p) {
        case 'c':
            putc_raw((char)va_arg(ap, int));
            written++;
            break;
        case 's': {
            const char *s = va_arg(ap, const char *);
            if (s == NULL) {
                s = "(null)";
            }
            while (*s != '\0') {
                putc_raw(*s++);
                written++;
            }
            break;
        }
        case 'd':
        case 'i': {
            int64_t v;
            if (longs >= 2) {
                v = va_arg(ap, long long);
            } else if (longs == 1) {
                v = va_arg(ap, long);
            } else {
                v = va_arg(ap, int);
            }
            if (v < 0) {
                putc_raw('-');
                written++;
                v = -v;
            }
            written += put_unsigned((uint64_t)v, 10, false, width, zero_pad, false);
            break;
        }
        case 'u': {
            uint64_t v;
            if (longs >= 2) {
                v = va_arg(ap, unsigned long long);
            } else if (longs == 1) {
                v = va_arg(ap, unsigned long);
            } else {
                v = va_arg(ap, unsigned int);
            }
            written += put_unsigned(v, 10, false, width, zero_pad, false);
            break;
        }
        case 'x':
        case 'X': {
            uint64_t v;
            if (longs >= 2) {
                v = va_arg(ap, unsigned long long);
            } else if (longs == 1) {
                v = va_arg(ap, unsigned long);
            } else {
                v = va_arg(ap, unsigned int);
            }
            written += put_unsigned(v, 16, *p == 'X', width, zero_pad, alt);
            break;
        }
        case 'p':
            putc_raw('0');
            putc_raw('x');
            written += 2;
            written += put_unsigned((uintptr_t)va_arg(ap, void *), 16, false, 0, false, false);
            break;
        default:
            /* Unknown conversion: print it verbatim so the bug is visible. */
            putc_raw('%');
            putc_raw(*p);
            written += 2;
            break;
        }
    }
    return written;
}

int kv_printf(const char *fmt, va_list ap)
{
    /* One line is atomic: a pre-empted task must not interleave its
     * characters with another task's line. Masking interrupts for the
     * duration of a console write is acceptable at 115200 baud for a
     * teaching kernel; a buffer would be the production answer. */
    bool crit = hal_critical_enter();
    int n = vprintf(fmt, ap);
    hal_critical_exit(crit);
    return n;
}

int k_printf(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int n = kv_printf(fmt, ap);
    va_end(ap);
    return n;
}
