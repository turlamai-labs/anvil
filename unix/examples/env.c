/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * env: writes the environment, one "NAME=value" a line, to descriptor
 * 1. The environment is an array of strings on the stack, NULL-ended,
 * whose address the kernel put in r2 (k_proc_execve): user_main keeps
 * it in environ (unistd.h), which is where getenv looks, and this
 * program lists. The smallest program that shows what execve hands
 * over: the lesson sets two names and execs this one.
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

__attribute__((noreturn)) void user_main(uint32_t argc, uint32_t argv, uint32_t envp)
{
    (void)argc;
    (void)argv;
    environ = (char **)envp;
    if (environ != NULL) {
        for (char **e = environ; *e != NULL; e++) {
            (void)write(1, *e, len(*e));
            (void)write(1, "\n", 1u);
        }
    }
    _exit(0);
}
