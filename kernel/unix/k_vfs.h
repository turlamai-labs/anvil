/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * The virtual file system: names to things. A path is looked up through
 * the mount table, one entry per file system, by the first component of
 * the path: "/dev/console" goes to whoever mounted "dev", "/bin/init" to
 * whoever mounted "bin". The file system that owns the rest of the path
 * answers with a vnode, which is all the rest of the kernel knows:
 *
 *   K_VNODE_DEV   a character device (k_dev.h): the vnode names it
 *   K_VNODE_FILE  a file: the vnode holds its bytes (read-only for now)
 *
 * The path grammar is deliberately a subset: it starts with '/', has
 * exactly two components separated by one '/', and neither component
 * is empty or longer than K_VFS_NAME_MAX. No ".", "..", no symlinks, no
 * directories below the mount point. Each of those is a lesson of its
 * own and arrives with the file system that needs it.
 */

#pragma once

#include <stdbool.h>
#include <stdint.h>

#include <kernel/unix/k_dev.h>

#define K_VFS_NAME_MAX 15u
#define K_MAX_MOUNTS 4u

typedef enum {
    K_VNODE_NONE,
    K_VNODE_DEV,
    K_VNODE_FILE,
} k_vnode_kind;

typedef struct k_vnode {
    k_vnode_kind kind;
    const char *name;   /* the second component of the path */
    const struct k_dev *dev;   /* K_VNODE_DEV */
    const uint8_t *data;       /* K_VNODE_FILE */
    uint32_t size;             /* K_VNODE_FILE */
} k_vnode;

/* Fills *out with the thing the file system holds under that name (the
 * second component of the path, without the '/'); false when there is
 * none. */
typedef bool (*k_vfs_lookup_fn)(const char *name, k_vnode *out);

/* Mounts a file system at "/<prefix>": every path whose first component
 * is prefix is handed to lookup. False when the table is full or the
 * prefix is mounted already. */
bool k_vfs_mount(const char *prefix, k_vfs_lookup_fn lookup);

/* Resolves a path. Returns false when the path is malformed, nothing is
 * mounted there, or the file system has no such entry. */
bool k_vfs_lookup(const char *path, k_vnode *out);

/* The device file system: mounts the device table at "/dev". */
void k_vfs_mount_dev(void);
