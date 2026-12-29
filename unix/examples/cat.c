/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * cat: copies descriptor 0 to descriptor 1 until the end of the file
 * (a read that returns 0), in pieces of 64 bytes (a pipe's worth). The
 * program a pipeline is for: "echo a | cat" is two processes and a pipe
 * between them, and "cat < file" is the file on the other end.
 */

#include <stddef.h>
#include <stdint.h>

#include <unistd.h>

__attribute__((noreturn)) void user_main(uint32_t argc, uint32_t argv)
{
    (void)argc;
    (void)argv;
    static char buf[64];
    for (;;) {
        int n = read(0, buf, sizeof(buf));
        if (n <= 0) {
            break;
        }
        (void)write(1, buf, (size_t)n);
    }
    _exit(0);
}
