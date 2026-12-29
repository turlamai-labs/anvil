/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * Memory management (sys/mman.h), for the programs of the unix
 * profile: anonymous memory. mmap gives the process zeroed pages at the
 * next free address of its address space (k_proc.h, K_SYS_MMAP), which
 * is a program's heap; the address is chosen by the kernel and `addr` is
 * ignored (there is no MAP_FIXED). munmap is not here: the memory goes
 * back when the process exits.
 */

#pragma once

#include <stddef.h>
#include <stdint.h>

#include <hal/user.h>
#include <unix/kernel/k_proc.h>

#define MAP_ANONYMOUS 1u   /* the only mapping there is */

static inline void *mmap(void *addr, size_t len)
{
    (void)addr;
    return (void *)hal_user_syscall(K_SYS_MMAP, (uint32_t)len, 0u, 0u);
}
