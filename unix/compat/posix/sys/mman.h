/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * Memory management (sys/mman.h), for the programs of the unix
 * profile. Two kinds of mapping, at the next free address of the
 * process's address space (k_proc.h, K_SYS_MMAP and K_SYS_MMAPFILE),
 * which the kernel chooses (there is no MAP_FIXED):
 *
 *   anonymous  zeroed pages (MAP_ANONYMOUS): a program's heap
 *   a file     the pages of a descriptor's file, read in when they are
 *              first touched: private (MAP_PRIVATE, the default) writes
 *              stay in the process, shared (MAP_SHARED) writes go back
 *              to the file at munmap and at exit
 *
 * munmap gives the pages of a range back; a shared file mapping is
 * written back first. A mapping of a file does not keep the file open.
 */

#pragma once

#include <stddef.h>
#include <stdint.h>

#include <fcntl.h>
#include <hal/user.h>
#include <unix/kernel/k_proc.h>

#define MAP_ANONYMOUS 1u
#define MAP_PRIVATE 2u
#define MAP_SHARED 4u
#define MAP_FAILED ((void *)-1)

/* The POSIX form: addr is ignored, prot is ignored (a private mapping
 * is read and write in the process, a shared one is what the file
 * takes), fd and offset name the file when flags is not MAP_ANONYMOUS
 * (then fd must be readable and offset a multiple of the page size).
 * Returns the address of the first page, or MAP_FAILED. */
static inline void *mmap(void *addr, size_t len, int prot, int flags, int fd, long offset)
{
    (void)addr;
    (void)prot;
    if ((flags & MAP_ANONYMOUS) != 0u) {
        return (void *)hal_user_syscall(K_SYS_MMAP, (uint32_t)len, 0u, 0u);
    }
    uint32_t off = (uint32_t)offset & 0x7fffffffu;
    if ((flags & MAP_SHARED) != 0u) {
        off |= 0x80000000u;
    }
    uint32_t r = hal_user_syscall(K_SYS_MMAPFILE, (uint32_t)fd, (uint32_t)len, off);
    return (r == 0xffffffffu) ? MAP_FAILED : (void *)r;
}

/* Unmaps the pages in [addr, addr + len) and gives them back; a shared
 * file mapping that starts at addr is written to the file first.
 * Returns 0, or -1 when no page of the range was mapped. */
static inline int munmap(void *addr, size_t len)
{
    return (int)hal_user_syscall(K_SYS_MUNMAP, (uint32_t)addr, (uint32_t)len, 0u);
}
