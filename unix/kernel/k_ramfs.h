/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * A RAM file system: files a program can write, kept in the pages of the
 * arena (k_page.h) and gone when the board is reset. It is mounted at
 * "/tmp" and is deliberately flat and small: K_RAMFS_FILES files, each
 * up to K_RAMFS_MAX_PAGES pages, no directories below the mount point,
 * no unlink. What it teaches is the part a ROM image cannot show: a
 * write goes through the vnode (k_vfs.h), the file grows page by page as
 * it is written, and a file is not a program (k_proc.c will not exec a
 * file whose bytes are not in place).
 *
 * A file is a struct k_ramfs_file: a name, a size and an array of page
 * pointers, each NULL until the file reaches it. A write never moves
 * bytes: it fills the page the position falls in.
 */

#pragma once

#include <stdint.h>

#define K_RAMFS_MOUNT "tmp"
#define K_RAMFS_FILES 8u
#define K_RAMFS_MAX_PAGES 8u   /* 32 KB per file */

/* Mounts the RAM file system at "/tmp". */
void k_ramfs_mount(void);
