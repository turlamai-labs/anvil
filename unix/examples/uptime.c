/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * uptime: how long the board has been running, from the one clock
 * there is (sys/time.h: the board has no time of day). One line:
 * "up 12.345 s". The seconds first, then the fraction to a millisecond.
 */

#include <stddef.h>
#include <stdint.h>

#include <sys/time.h>
#include <unistd.h>

static void say(const char *s)
{
    unsigned n = 0u;
    while (s[n] != '\0') {
        n++;
    }
    (void)write(1, s, n);
}

/* Writes n as decimal, at least `width` digits (zeros in front). */
static void say_number(unsigned n, unsigned width)
{
    char digits[10];
    unsigned i = 0u;
    do {
        digits[i++] = (char)('0' + n % 10u);
        n /= 10u;
    } while (n != 0u || i < width);
    while (i > 0u) {
        (void)write(1, &digits[--i], 1u);
    }
}

__attribute__((noreturn)) void user_main(uint32_t argc, uint32_t argv)
{
    (void)argc;
    (void)argv;
    struct timeval tv;
    (void)gettimeofday(&tv, NULL);
    say("up ");
    say_number((unsigned)tv.tv_sec, 1u);
    say(".");
    say_number((unsigned)tv.tv_usec / 1000u, 3u);
    say(" s\n");
    _exit(0);
}
