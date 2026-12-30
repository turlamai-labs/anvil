/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * The clock and sleeping (time.h), for the programs of the unix
 * profile. A subset, with the subset written here:
 *
 *   time_t, struct timespec   seconds and nanoseconds
 *   CLOCK_REALTIME, CLOCK_MONOTONIC
 *   clock_gettime             the clock's reading
 *   nanosleep                 sleeps for a time
 *
 * The board has no time of day, so there is one clock: milliseconds
 * since the board started (the kernel's own count, which the tickless
 * idle keeps whole). Both clocks answer it; a program that needs a
 * date sets one from outside, and that is not here yet.
 *
 * A sleep is the request rounded up to the next tick boundary of the
 * kernel's tick (100 ms) and at most a tick more: the kernel sleeps to
 * the next tick and asks the clock again, so a 1 ms request is up to
 * 100 ms and a 250 ms one between 250 and 350 ms.
 */

#pragma once

#include <hal/user.h>
#include <unix/kernel/k_proc.h>

typedef long time_t;

struct timespec {
    time_t tv_sec;   /* seconds */
    long tv_nsec;    /* nanoseconds, 0 to 999999999 */
};

#define CLOCK_REALTIME 0u
#define CLOCK_MONOTONIC 1u

/* Fills *ts with the clock's reading: 0, or -1 (EINVAL) for a clock
 * other than the two above. */
static inline int clock_gettime(unsigned clock, struct timespec *ts)
{
    return (int)hal_user_syscall(K_SYS_CLOCK_GETTIME, clock, (uint32_t)ts, 0u);
}

/* Sleeps for the time in *req (the call is not interrupted here: the
 * time left, written to *rem when it is not NULL, is zero). 0, or -1
 * (EFAULT) when req is NULL. */
static inline int nanosleep(const struct timespec *req, struct timespec *rem)
{
    return (int)hal_user_syscall(K_SYS_NANOSLEEP, (uint32_t)req, (uint32_t)rem, 0u);
}
