/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * Scheduling (sched.h), for the programs of the unix profile: the one
 * call a program without priorities needs, yielding the processor.
 */

#pragma once

#include <hal/user.h>
#include <unix/kernel/k_proc.h>

/* Gives the rest of this turn up: the scheduler runs the next ready
 * process or thread, and this one in its turn. Always 0. */
static inline int sched_yield(void)
{
    return (int)hal_user_syscall(K_SYS_YIELD, 0u, 0u, 0u);
}
