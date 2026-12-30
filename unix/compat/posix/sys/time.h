/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * The time of day as the kernel knows it (sys/time.h), for the programs
 * of the unix profile. A subset, with the subset written here:
 *
 *   struct timeval    seconds and microseconds
 *   gettimeofday      the clock's reading
 *
 * The board has no time of day: the reading is time since the board
 * started, in microseconds, the same clock as time.h.
 */

#pragma once

#include <hal/user.h>
#include <unix/kernel/k_proc.h>

struct timeval {
    long tv_sec;    /* seconds */
    long tv_usec;   /* microseconds, 0 to 999999 */
};

/* Fills *tv with the clock's reading (tz is not used and may be NULL,
 * as POSIX allows); always 0. */
static inline int gettimeofday(struct timeval *tv, void *tz)
{
    (void)tz;
    return (int)hal_user_syscall(K_SYS_GETTIMEOFDAY, (uint32_t)tv, 0u, 0u);
}
