/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * cat: copies descriptor 0 to descriptor 1 until the end of the file
 * (a read that returns 0), in pieces of 64 bytes (a pipe's worth). With
 * file names it copies each file in turn instead, and says when one
 * cannot be read. The program a pipeline is for: "echo a | cat" is two
 * processes and a pipe between them, "cat < file" is the file on the
 * other end, and "cat a.txt b.txt" is both files, one after the other.
 */

#include <stddef.h>
#include <stdint.h>

#include <fcntl.h>
#include <unistd.h>

static void copy(int fd)
{
    static char buf[64];
    for (;;) {
        int n = read(fd, buf, sizeof(buf));
        if (n <= 0) {
            break;
        }
        (void)write(1, buf, (size_t)n);
    }
}

__attribute__((noreturn)) void user_main(uint32_t argc, uint32_t argv)
{
    char **args = (char **)argv;
    if (argc < 2u || args == NULL || args[1] == NULL) {
        copy(0);
        _exit(0);
    }
    for (unsigned i = 1u; i < argc && args[i] != NULL; i++) {
        int fd = open(args[i], O_RDONLY);
        if (fd < 0) {
            static const char msg[] = "cat: cannot read ";
            unsigned n = 0u;
            while (args[i][n] != '\0' && n < 64u) {
                n++;
            }
            (void)write(2, msg, sizeof(msg) - 1u);
            (void)write(2, args[i], n);
            (void)write(2, "\n", 1u);
            continue;
        }
        copy(fd);
        close(fd);
    }
    _exit(0);
}
