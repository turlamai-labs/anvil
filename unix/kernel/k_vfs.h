/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * The virtual file system: names to things. A path is looked up through
 * the mount table, one entry per file system, by the first component of
 * the path: "/dev/console" goes to whoever mounted "dev", "/bin/etc/motd"
 * to whoever mounted "bin", "/tmp/hello" to whoever mounted "tmp". The
 * file system that owns the rest of the path walks that rest and answers
 * with a vnode, which is all the rest of the kernel knows:
 *
 *   K_VNODE_DEV   a character device (k_dev.h): the vnode names it
 *   K_VNODE_FILE  a file: the vnode says how to read it (and write it,
 *                 when the file system can)
 *   K_VNODE_DIR   a directory: the vnode holds a way to list its entries
 *   K_VNODE_BLK   a block device (k_blk.h): the vnode names it and gives
 *                 it read and write functions over its sectors, so it is
 *                 read and written by position like a file
 *
 * A file's bytes are read through the vnode's read function, so the
 * kernel never cares where the bytes are: in the ROM image in place
 * (k_romfs.c) or in pages of RAM (k_ramfs.c). A file system that can
 * write gives a write function, and a create function to the mount
 * table, so that open with O_CREAT can make a file (k_file.h).
 *
 * A path starts with '/' (absolute) or not (relative to the working
 * directory of the process that made it, k_proc.h), and its components,
 * separated by one or more '/', are names of 1 to K_VFS_NAME_MAX
 * characters or "." or "..". The kernel makes the path absolute and
 * clean before a file system sees it (k_vfs_normalize): "." is dropped
 * and ".." takes the component before it off (the root's ".." is the
 * root), which is the same answer a walk through the directories would
 * give, since nothing is mounted inside a directory and there are no
 * symbolic links. No symlinks. A path that is only the mount point
 * ("/bin", "/dev") is the file system's root, a directory.
 *
 * A file system that can write may also make directories (mkdir) and
 * remove entries (remove: a file, or a directory that is empty), and
 * both may be NULL for one that cannot. Removing an entry is not
 * removing an open file: the file layer (k_file.h) refuses to remove
 * what a descriptor still holds.
 */

#pragma once

#include <stdbool.h>
#include <stdint.h>

#include <unix/kernel/k_blk.h>
#include <unix/kernel/k_dev.h>

#define K_VFS_NAME_MAX 15u
/* A clean absolute path, "/" included, fits in this many characters. */
#define K_VFS_PATH_MAX 63u
/* Mount points: four made at boot (/bin, /tmp, /dev, /disk) and two free
 * for mount (k_vfs_bind) at run time. */
#define K_MAX_MOUNTS 6u

typedef enum {
    K_VNODE_NONE,
    K_VNODE_DEV,
    K_VNODE_FILE,
    K_VNODE_DIR,
    K_VNODE_BLK,
    K_VNODE_LINK,   /* a symbolic link: its bytes are the path it names (read only) */
} k_vnode_kind;

/* How many symbolic links one lookup follows before it gives up (ELOOP). */
#define K_VFS_LINK_DEPTH 8u

typedef struct k_vnode k_vnode;

/* Makes *out a vnode of no kind with the name and nothing else: every
 * function pointer NULL. Every file system starts here and fills in what
 * it has, so a field added here later is NULL where nobody set it. */
void k_vnode_init(k_vnode *out, const char *name);

/* Lists a directory: the name of the entry at `index`, or false past the
 * last one. The file system that answered the vnode answers this too. */
typedef bool (*k_vfs_readdir_fn)(const k_vnode *dir, uint32_t index, const char **name);

/* Reads a file: up to n bytes from `pos` into buf (a kernel buffer);
 * returns the number read, 0 at the end. */
typedef int (*k_vfs_read_fn)(const k_vnode *file, uint32_t pos, uint8_t *buf, uint32_t n);

/* Writes a file (NULL when the file system is read-only): n bytes at
 * `pos`, extending the file; returns the number written or -1 when the
 * file system has no room. */
typedef int (*k_vfs_write_fn)(k_vnode *file, uint32_t pos, const uint8_t *buf, uint32_t n);
/* Makes the file `size` bytes long (NULL for a file system that cannot):
 * the bytes past `size` are gone, the blocks they were in are free
 * again, and a file made longer is zero where it had nothing. open with
 * K_OPEN_TRUNC asks for 0; ftruncate and truncate call it (k_file.h). */
typedef int (*k_vfs_truncate_fn)(k_vnode *file, uint32_t size);

/* The file's size as the file system holds it now (not the copy the
 * vnode made when the path was resolved), for an open with K_OPEN_APPEND
 * whose every write goes to the end even when another description made
 * the file longer since; NULL for a vnode whose copy is the file. */
typedef uint32_t (*k_vfs_size_fn)(const k_vnode *file);

/* What a read or write function returns when it has nothing now but
 * would later (a pipe with no bytes in it, no room left in it). The file
 * layer then calls the vnode's wait hook, blocks the process
 * (k_proc_block) and the call is made again once something woke it. */
#define K_VFS_WOULD_BLOCK (-2)

/* Functions of a vnode that can be waited on (a pipe); NULL for a file.
 * opened and closed: a description of the vnode was made or given up
 * (k_file.h), which is how the vnode knows who is left on the other
 * side, and so when a read is at the end of the file. ready: whether a
 * read (or a write) at `pos` would be answered now (1), would block (0),
 * or can never be answered (0: nothing to wait for; a broken pipe); NULL
 * means always ready, which is true of a file and a device. wait: puts
 * the running process among those the vnode wakes when it becomes ready
 * (k_proc_wake); the caller then blocks the process (k_proc_block) and
 * the call is made again when it runs. */
typedef void (*k_vfs_notify_fn)(const k_vnode *v);
typedef int (*k_vfs_ready_fn)(const k_vnode *v, uint32_t pos, bool write);
typedef void (*k_vfs_wait_fn)(const k_vnode *v, bool write);

struct k_vnode {
    k_vnode_kind kind;
    const char *name;            /* the last component of the path */
    const struct k_dev *dev;     /* K_VNODE_DEV */
    const struct k_blk *blk;     /* K_VNODE_BLK */
    const uint8_t *data;         /* K_VNODE_DIR: the fs's own; K_VNODE_FILE: in place, when
                                  * the file system keeps its bytes in one array (NULL then
                                  * only for a file system that uses fs_data) */
    void *fs_data;               /* K_VNODE_FILE: the fs's own handle (k_ramfs.c) */
    uint32_t size;               /* K_VNODE_FILE, K_VNODE_BLK: bytes; K_VNODE_DIR: the fs's own */
    bool stream;                 /* K_VNODE_FILE: bytes in sequence and no position (a
                                  * pipe): the read function decides the end, not size */
    k_vfs_readdir_fn readdir;    /* K_VNODE_DIR, NULL otherwise */
    k_vfs_read_fn read;          /* K_VNODE_FILE, K_VNODE_BLK; NULL otherwise */
    k_vfs_write_fn write;        /* K_VNODE_FILE, K_VNODE_BLK; NULL when it cannot be written */
    k_vfs_truncate_fn truncate;  /* K_VNODE_FILE, NULL when it cannot be made empty */
    k_vfs_size_fn size_fn;       /* K_VNODE_FILE, NULL when the copy above is the file */
    k_vfs_notify_fn opened;      /* NULL unless the vnode can be waited on */
    k_vfs_notify_fn closed;
    k_vfs_ready_fn ready;
    k_vfs_wait_fn wait;
    const char *mount;          /* the prefix of the mount that answered (NULL for the kernel's own) */
};

/* Fills *out with the thing the file system holds at that path: the path
 * below the mount point, clean and absolute, components separated by
 * '/', with "" for the mount point itself. False when there is no such
 * entry or a component in the middle is not a directory. */
typedef bool (*k_vfs_lookup_fn)(const char *path, k_vnode *out);

/* Makes a file at that path in the file system and fills *out with it;
 * NULL for a read-only file system. False when the directory is not
 * there or already has an entry of that name. */
typedef bool (*k_vfs_create_fn)(const char *path, k_vnode *out);

/* Makes a directory at that path; NULL for a file system without
 * directories of its own. False when the directory is not there or
 * already has an entry of that name. */
typedef bool (*k_vfs_mkdir_fn)(const char *path);

/* Removes the entry at that path: a file (`directory` false) or a
 * directory that is empty (`directory` true); NULL for a read-only file
 * system. False when there is no entry of that kind there. */
typedef bool (*k_vfs_remove_fn)(const char *path, bool directory);

/* Makes a second name for a file (`existing`, in this file system) at
 * `path`; NULL for a file system without hard links. False when the
 * first is not a file, the directory of the second is not there or
 * already has an entry of that name. */
typedef bool (*k_vfs_link_fn)(const char *existing, const char *path);

/* Moves the entry at `from` to `to` (both in this file system): what
 * `to` named before is removed first (a file, or an empty directory,
 * and only when `from` is of the other kind or an empty directory
 * too); NULL for a read-only file system. False when `from` is not
 * there, `to` cannot be replaced, or `to` is a directory inside
 * `from`. */
typedef bool (*k_vfs_rename_fn)(const char *from, const char *to);

/* Makes a symbolic link at `path` whose text is `target`: an entry of
 * its own kind whose bytes are the target. NULL for a file system
 * without symbolic links. False when the directory is not there or
 * already has an entry of that name. */
typedef bool (*k_vfs_symlink_fn)(const char *target, const char *path);

/* Mounts a file system at "/<prefix>": every path whose first component
 * is prefix is handed to lookup. `create`, `mkdir`, `remove`, `link`,
 * `rename` and `symlink` may be NULL (read-only, or no directories, or
 * no links). False when the table is full or the prefix is mounted
 * already. */
bool k_vfs_mount(const char *prefix, k_vfs_lookup_fn lookup, k_vfs_create_fn create,
                 k_vfs_mkdir_fn mkdir, k_vfs_remove_fn remove, k_vfs_link_fn link,
                 k_vfs_rename_fn rename, k_vfs_symlink_fn symlink);

/* Makes `path` absolute under `cwd` (the working directory; "/" when
 * NULL) and clean: "." dropped, ".." resolved against the components
 * before it, repeated '/' collapsed, no '/' at the end. Writes the
 * result, at most K_VFS_PATH_MAX characters, to `out` (one more byte
 * for the terminator). False when the path is malformed or too long. */
bool k_vfs_normalize(const char *path, const char *cwd, char out[K_VFS_PATH_MAX + 1u]);

/* Resolves a path relative to `cwd`, following a symbolic link named by
 * the last component (the target is taken relative to the link's
 * directory unless it starts with '/'; up to K_VFS_LINK_DEPTH links, then
 * false with ELOOP). Returns false when the path is malformed, nothing is
 * mounted there, or the file system has no such entry. A link in the
 * middle of a path is not followed: the file system's walk finds a link
 * where it needs a directory. */
bool k_vfs_lookup(const char *path, const char *cwd, k_vnode *out);

/* As k_vfs_lookup, and a symbolic link is answered as itself (its kind
 * is K_VNODE_LINK and its bytes the target). */
bool k_vfs_lookup_link(const char *path, const char *cwd, k_vnode *out);

/* Makes a symbolic link; false when nothing is mounted there, the file
 * system has no symbolic links, or the directory already has an entry
 * of that name. */
bool k_vfs_symlink(const char *target, const char *path, const char *cwd);

/* Copies the target of the link at the path into `buf` (at most `n`
 * bytes, not terminated) and returns its length; -1 when the path does
 * not resolve to a symbolic link. */
int k_vfs_readlink(const char *path, const char *cwd, char *buf, uint32_t n);

/* Mounts the file system mounted at "/<source>" at "/<target>" too, as
 * it is (a second name for the same file system: what one name writes
 * the other reads). Both are one component. 0, or -EINVAL (a name that
 * is not one component), -ENOENT (nothing is mounted at source),
 * -EBUSY (target is mounted already), -ENFILE (the table is full). A
 * file system made at run time is not here: the RAM file system and
 * the disk's are made once, at boot. */
int k_vfs_bind(const char *source, const char *target);

/* Takes the file system mounted at "/<target>" away: paths under it
 * answer nothing from now on. 0, or -ENOENT (nothing is mounted
 * there). The caller refuses when a descriptor is open on it
 * (k_file_umount). */
int k_vfs_umount(const char *target);

/* Whether a path is "/name" with name one component of at most
 * K_VFS_NAME_MAX characters: the only mount points there are. */
bool k_vfs_mount_point(const char *path, const char *cwd, char *name);

/* Makes the file at the path in the file system mounted there, and fills
 * *out with it; false when nothing is mounted there, the file system is
 * read-only or already has an entry there. */
bool k_vfs_create(const char *path, const char *cwd, k_vnode *out);

/* Makes a directory at the path; false when nothing is mounted there,
 * the file system has no directories or already has an entry there. */
bool k_vfs_mkdir(const char *path, const char *cwd);

/* Removes the entry at the path: a file, or an empty directory
 * (`directory`); false when nothing is mounted there, the file system
 * is read-only or there is no entry of that kind there. */
bool k_vfs_remove(const char *path, const char *cwd, bool directory);

/* Makes a second name for a file: false when the two paths are not in
 * one file system, that file system has no links, the first is not a
 * file or the second's directory already has an entry of that name. */
bool k_vfs_link(const char *existing, const char *path, const char *cwd);

/* Moves an entry to a new name; false when the two paths are not in one
 * file system, that file system cannot rename, or the file system
 * refuses (k_vfs_rename_fn). An open file may be renamed: what its
 * descriptors hold is the file, not the name. */
bool k_vfs_rename(const char *from, const char *to, const char *cwd);

/* The entry of `dir` at `index` (in the file system's order), false past
 * the last one and for a vnode that is not a directory. */
bool k_vfs_readdir(const k_vnode *dir, uint32_t index, const char **name);

/* The device file system: the device table (character devices) and the
 * block device table as the entries of "/dev". */
void k_vfs_mount_dev(void);
