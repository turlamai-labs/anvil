/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * A RAM file system: files a program can write, kept in the pages of the
 * arena (k_page.h) and gone when the board is reset. It is mounted at
 * "/tmp" and is deliberately small: K_RAMFS_NODES entries (the root,
 * directories and files together), each file up to K_RAMFS_MAX_PAGES
 * pages. Directories are entries too (mkdir, rmdir when empty), a file
 * is removed with its pages (unlink), and "." and ".." are resolved by
 * the kernel's path cleaning (k_vfs.h), which this file system's walk
 * accepts as well. What it teaches is the part a ROM image cannot show:
 * a write goes through the vnode (k_vfs.h), the file grows page by page
 * as it is written, a file is not a program (k_proc.c will not exec a
 * file whose bytes are not in place), and a directory is an entry whose
 * children name it as their parent.
 *
 * An entry is a struct k_ramfs_node: a name, a parent (the index of the
 * entry holding it; the root is its own parent), and for a file a size
 * and an array of page addresses, each 0 until the file reaches it. A
 * write never moves bytes: it fills the page the position falls in. A
 * directory lists the entries whose parent it is, in table order.
 */

#pragma once

#include <stdint.h>

#define K_RAMFS_MOUNT "tmp"
#define K_RAMFS_NODES 16u      /* the root, directories and files together */
#define K_RAMFS_MAX_PAGES 8u   /* 32 KB per file */

/* Mounts the RAM file system at "/tmp": an empty root. */
void k_ramfs_mount(void);
