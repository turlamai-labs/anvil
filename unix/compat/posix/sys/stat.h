/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * Files (sys/stat.h): mkdir and stat. The RAM file system (k_ramfs.c)
 * is the one that can make directories; the ROM image is read-only.
 *
 * stat answers two things about a path, the fields of a Unix stat
 * buffer a program here can use: the kind of the entry and, for a
 * file, its size. There is no owner, no times and no permissions:
 * nothing in Bellows has them (no users, no clock a program may read,
 * no permission check anywhere), and a buffer full of zeros would say
 * more than is true.
 */

#pragma once

#include <stddef.h>

#include <hal/user.h>
#include <unix/kernel/k_proc.h>

/* The kinds, the kernel's own numbers (k_vfs.h) rather than Unix's: a
 * program compares st_mode with one of these, and that is all it can
 * do with it. */
#define S_IFCHR 1u
#define S_IFREG 2u
#define S_IFDIR 3u
#define S_IFBLK 4u

struct stat {
    unsigned st_mode;   /* S_IFCHR, S_IFREG, S_IFDIR or S_IFBLK */
    size_t st_size;     /* a file's bytes, a block device's bytes; 0 for anything else */
};

/* Makes a directory at `path` (relative to the working directory);
 * returns 0, or -1 when a component before it is not a directory or
 * the entry is there already. */
static inline int mkdir(const char *path)
{
    return (int)hal_user_syscall(K_SYS_MKDIR, (uint32_t)path, 0u, 0u);
}

/* Fills *st with what `path` names; 0, or -1 when the path does not
 * resolve (and *st is then not written). */
static inline int stat(const char *path, struct stat *st)
{
    return (int)hal_user_syscall(K_SYS_STAT, (uint32_t)path, (uint32_t)st, 0u);
}
