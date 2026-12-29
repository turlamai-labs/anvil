/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * echo: writes its arguments to descriptor 1, one space between them
 * and a newline after the last. The smallest program that uses the
 * arguments of an exec: the kernel put them on the stack
 * (k_proc_execve) and main reads them as any C program does, argc in
 * r0 and argv in r1. With no arguments it writes the newline alone.
 */

#include <stddef.h>
#include <stdint.h>

#include <unistd.h>

static unsigned len(const char *s)
{
    unsigned n = 0u;
    while (s[n] != '\0') {
        n++;
    }
    return n;
}

__attribute__((noreturn)) void user_main(uint32_t argc, uint32_t argv)
{
    char **args = (char **)argv;
    for (uint32_t i = 1u; i < argc; i++) {
        if (i > 1u) {
            (void)write(1, " ", 1u);
        }
        (void)write(1, args[i], len(args[i]));
    }
    (void)write(1, "\n", 1u);
    _exit(0);
}
