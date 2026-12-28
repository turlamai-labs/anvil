/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * The virtual file system: names to things. A path is looked up through
 * the mount table, one entry per file system, by the first component of
 * the path: "/dev/console" goes to whoever mounted "dev", "/bin/etc/motd"
 * to whoever mounted "bin". The file system that owns the rest of the path
 * walks that rest and answers with a vnode, which is all the rest of the
 * kernel knows:
 *
 *   K_VNODE_DEV   a character device (k_dev.h): the vnode names it
 *   K_VNODE_FILE  a file: the vnode holds its bytes (read-only for now)
 *   K_VNODE_DIR   a directory: the vnode holds a way to list its entries
 *
 * The path grammar is deliberately a subset: it starts with '/', every
 * component is 1 to K_VFS_NAME_MAX characters, components are separated
 * by exactly one '/', and "." and ".." are not names (a path with either
 * is malformed). No symlinks. A path that is only the mount point
 * ("/bin", "/dev") is the file system's root, a directory.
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
    K_VNODE_DIR,
} k_vnode_kind;

typedef struct k_vnode k_vnode;

/* Lists a directory: the name of the entry at `index`, or false past the
 * last one. The file system that answered the vnode answers this too. */
typedef bool (*k_vfs_readdir_fn)(const k_vnode *dir, uint32_t index, const char **name);

struct k_vnode {
    k_vnode_kind kind;
    const char *name;            /* the last component of the path */
    const struct k_dev *dev;    /* K_VNODE_DEV */
    const uint8_t *data;         /* K_VNODE_FILE: its bytes; K_VNODE_DIR: the fs's own */
    uint32_t size;               /* K_VNODE_FILE: bytes; K_VNODE_DIR: the fs's own */
    k_vfs_readdir_fn readdir;    /* K_VNODE_DIR, NULL otherwise */
};

/* Fills *out with the thing the file system holds at that path: the path
 * below the mount point, components separated by '/', with "" for the
 * mount point itself. False when there is no such entry or a component
 * in the middle is not a directory. */
typedef bool (*k_vfs_lookup_fn)(const char *path, k_vnode *out);

/* Mounts a file system at "/<prefix>": every path whose first component
 * is prefix is handed to lookup. False when the table is full or the
 * prefix is mounted already. */
bool k_vfs_mount(const char *prefix, k_vfs_lookup_fn lookup);

/* Resolves a path. Returns false when the path is malformed, nothing is
 * mounted there, or the file system has no such entry. */
bool k_vfs_lookup(const char *path, k_vnode *out);

/* The entry of `dir` at `index` (in the file system's order), false past
 * the last one and for a vnode that is not a directory. */
bool k_vfs_readdir(const k_vnode *dir, uint32_t index, const char **name);

/* The device file system: mounts the device table at "/dev". */
void k_vfs_mount_dev(void);
