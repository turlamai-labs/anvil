/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * Files (sys/stat.h): mkdir. The RAM file system (k_ramfs.c) is the one
 * that can make directories; the ROM image is read-only. No stat here:
 * a file's kind is known from what open and the directory listing say.
 */

#pragma once

#include <hal/user.h>
#include <unix/kernel/k_proc.h>

/* Makes a directory at `path` (relative to the working directory);
 * returns 0, or -1 when a component before it is not a directory or
 * the entry is there already. */
static inline int mkdir(const char *path)
{
    return (int)hal_user_syscall(K_SYS_MKDIR, (uint32_t)path, 0u, 0u);
}