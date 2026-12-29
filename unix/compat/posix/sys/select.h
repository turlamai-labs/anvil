/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * Waiting for one of several files (sys/select.h), for the programs of
 * the unix profile. A subset, with the subset written here:
 *
 *   fd_set                        one word, a bit per descriptor
 *   FD_ZERO, FD_SET, FD_ISSET     the three the lesson needs
 *   select                        which of the descriptors are ready
 *
 * An fd_set holds descriptors 0 to 31. select looks at the descriptors
 * below nfds in the read set and the write set, rewrites both with the
 * ones a read (a write) would answer now, and returns how many are;
 * when none would, the process waits until one is (a pipe gets bytes
 * or room, or its other side closes). A file and the console are always
 * ready. -1 when a set names a descriptor that is not open, or nothing
 * is ready and nothing asked about can ever become ready is 0, as in
 * POSIX with a zero timeout. errno (errno.h) says EBADF for the first.
 */

#pragma once

#include <stdint.h>

#include <hal/user.h>
#include <unix/kernel/k_file.h>

typedef uint32_t fd_set;

#define FD_ZERO(set) (*(set) = 0u)
#define FD_SET(fd, set) (*(set) |= (fd_set)1u << (fd))
#define FD_ISSET(fd, set) ((*(set) >> (fd)) & 1u)

/* readfds and writefds may be NULL (nothing asked about that way).
 * select waits as long as it takes; select_timeout gives up after
 * `ticks` of the kernel's tick (100 ms) and answers 0 with both sets
 * empty when nothing became ready in time. */
static inline int select_timeout(int nfds, fd_set *readfds, fd_set *writefds, unsigned ticks)
{
    uint32_t r = readfds != NULL ? *readfds : 0u;
    uint32_t w = writefds != NULL ? *writefds : 0u;
    int n = (int)hal_user_syscall(K_SYS_SELECT, ((uint32_t)ticks << 8) | (uint32_t)nfds,
                                  (uint32_t)&r, (uint32_t)&w);
    if (n >= 0) {
        if (readfds != NULL) {
            *readfds = r;
        }
        if (writefds != NULL) {
            *writefds = w;
        }
    }
    return n;
}

static inline int select(int nfds, fd_set *readfds, fd_set *writefds)
{
    return select_timeout(nfds, readfds, writefds, 0u);
}
