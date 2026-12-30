/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * Open files for the unix profile. Two layers, as in Unix:
 *
 *   An open file description (struct k_file) is one opening of a file:
 *   the vnode and the position in it. It lives in a kernel-wide table,
 *   and is shared by every descriptor that refers to it.
 *
 *   A descriptor is a small number per process (K_MAX_FDS of them) that
 *   points at a description. fork copies the table, so parent and child
 *   share the descriptions: a read by the child moves the position the
 *   parent sees. That is what makes "|"-style sharing between processes
 *   work later.
 *
 * A description is freed when its last descriptor closes or its owner
 * exits. There is no dup or pipe yet; both are small additions to this
 * file. Reads and writes take kernel buffers: the system call layer
 * (k_user.h) copies between the program and these.
 */

#pragma once

#include <stdbool.h>
#include <stdint.h>

#include <unix/kernel/k_proc.h>
#include <unix/kernel/k_vfs.h>

#define K_MAX_FDS 8u      /* descriptors per process */
#define K_OPEN_MAX 16u    /* open file descriptions in the kernel */
#define K_FD_NONE (-1)
#define K_FD_SET_MAX 32u  /* descriptors a select set can hold (one word) */

/* dup2 (k_file_dup2). */
#define K_SYS_DUP2 31u
/* select: a0 the number of descriptors to look at in its low 8 bits
 * and a time limit in kernel ticks above them (0: no limit), a1 and a2
 * user addresses of the read and write sets (a word of bits, 0 for
 * none); the sets are rewritten with the descriptors ready, the result
 * is how many are, or 0 when the limit ran out with none (k_file_select). */
#define K_SYS_SELECT 34u

/* Flags of k_file_open, the same values as POSIX's O_*
 * (unix/compat/posix/fcntl.h). */
#define K_OPEN_RDONLY 0u
#define K_OPEN_WRONLY 1u
#define K_OPEN_RDWR 2u
#define K_OPEN_CREAT 4u   /* make the file when it is not there (k_ramfs) */
#define K_OPEN_TRUNC 8u   /* make the file empty first (a file system that can: k_vfs.h) */
#define K_OPEN_APPEND 16u  /* every write goes to the end of the file, wherever the position is */

/* Opens the path for the process and returns its descriptor (the lowest
 * free one), or K_FD_NONE when the path does not resolve, the process
 * has no descriptor left or the table of descriptions is full. With
 * K_OPEN_CREAT a missing file is made in the file system mounted there
 * (false from the file system when it is read-only: /bin, /dev). */
int k_file_open(k_pid pid, const char *path, uint32_t flags);

/* Opens a vnode the kernel already has (a pipe's end, k_pipe.h) under
 * the flags; K_FD_NONE when no descriptor or description is free. */
int k_file_open_vnode(k_pid pid, const k_vnode *vnode, uint32_t flags);

/* A new descriptor for the same open file description (the same
 * position): POSIX dup. K_FD_NONE when nothing is free or fd is bad. */
int k_file_dup(k_pid pid, int fd);

/* dup2: makes `newfd` a descriptor for the same description as `oldfd`
 * (closing what `newfd` held, if anything). Returns newfd, or
 * K_FD_NONE when newfd is out of range or oldfd is bad. */
int k_file_dup2(k_pid pid, int oldfd, int newfd);

/* select: for every descriptor below `nfds` that is set in *readfds or
 * *writefds, whether a read (a write) would be answered now. When none
 * would, the process is put among the waiters of every vnode it asked
 * about and blocked until one is ready (k_proc_block), or until
 * `timeout_ticks` of the kernel's tick have passed when it is not 0
 * (k_proc_block_until): the call is made again then and answers 0 with
 * both words empty if nothing became ready in time. The two words are
 * rewritten with the descriptors that are ready; the return value is how
 * many are, or -1 on a bad descriptor. */
int k_file_select(k_pid pid, uint32_t nfds, uint32_t *readfds, uint32_t *writefds, uint32_t timeout_ticks);

/* Reads up to n bytes into the kernel buffer buf; returns the number of
 * bytes read (0 at end of file), or -1 on a bad descriptor or a
 * descriptor opened for writing only. */
int k_file_read(k_pid pid, int fd, uint8_t *buf, uint32_t n);

/* Writes n bytes from the kernel buffer buf; returns the number written,
 * or -1 on a bad descriptor, a descriptor opened for reading only, or a
 * vnode that cannot be written. */
int k_file_write(k_pid pid, int fd, const uint8_t *buf, uint32_t n);

/* lseek: sets the position of the open file description to offset from
 * the start (K_SEEK_SET), the current position (K_SEEK_CUR) or the end
 * (K_SEEK_END; a file's or a block device's size), and writes it to *pos.
 * Returns 0, or -1 on a bad descriptor, a vnode with no position (a pipe,
 * a character device, a directory) or a position before the start. A
 * position past the end is kept: the next read finds the end of the file,
 * the next write makes the file longer over what is between. */
#define K_SEEK_SET 0u
#define K_SEEK_CUR 1u
#define K_SEEK_END 2u
int k_file_lseek(k_pid pid, int fd, int32_t offset, uint32_t whence, uint32_t *pos);

/* Closes the descriptor (the description when that was its last one).
 * Returns 0, or -1 on a bad descriptor. */
int k_file_close(k_pid pid, int fd);

/* Copies the vnode of the descriptor into *out; false on a bad
 * descriptor. The copy is what a mapping of the file keeps (k_proc.c):
 * it names the file for as long as the mapping does, open or not. */
bool k_file_vnode(k_pid pid, int fd, k_vnode *out);

/* Makes the child's descriptors the parent's, sharing the descriptions. */
void k_file_fork(k_pid parent, k_pid child);

/* Closes every descriptor of the process: the process has exited. */
void k_file_exit(k_pid pid);

/* The entry calls of the writable file system (k_ramfs.c), on paths
 * relative to `cwd`. mkdir: makes a directory, 0 or -1 when nothing is
 * mounted there, the file system cannot, or the entry is there. chdir:
 * the path must be a directory; writes its clean absolute form to
 * `out` (the new working directory of the caller), 0 or -1. unlink:
 * removes a file (`directory` false) or an empty directory (true); -1
 * when no process may remove a file a descriptor still holds (Bellows
 * has no "unlinked but open" file), as well as for the reasons mkdir
 * fails. */
int k_file_mkdir(const char *path, const char *cwd);
int k_file_chdir(const char *path, const char *cwd, char out[K_VFS_PATH_MAX + 1u]);
int k_file_unlink(const char *path, const char *cwd, bool directory);
/* rename: moves the entry at `from` to `to` (k_vfs_rename); -1 as well
 * when `to` names a file a descriptor still holds, which would be
 * removed under it (the same reason as unlink). What `from` names may
 * be open: it keeps its inode. */
int k_file_rename(const char *from, const char *to, const char *cwd);
/* link: a second name for the file at `existing` (k_vfs_link); -1 when
 * `existing` is not there or `path` is. Every call here says why it
 * failed in k_errno (k_errno.h). */
int k_file_link(const char *existing, const char *path, const char *cwd);
/* symlink: a symbolic link at `path` whose text is `target` (k_vfs_symlink);
 * -1 when the directory is not there, has an entry of that name already,
 * or its file system has no symbolic links. readlink: copies the target
 * of the link at `path` into `buf` (at most `n` bytes) and returns its
 * length, or -1 when the path does not name a symbolic link. stat_link:
 * as k_file_stat, the link itself and not what it names. Each says why
 * in k_errno (k_errno.h). */
int k_file_symlink(const char *target, const char *path, const char *cwd);
int k_file_readlink(const char *path, const char *cwd, char *buf, uint32_t n);
int k_file_stat_link(const char *path, const char *cwd, uint32_t *kind, uint32_t *size);
/* mount: the file system at `source` (a mount point) is mounted at
 * `target` (a mount point not mounted) too; -1 with EINVAL for a path
 * that is not "/" and one name, ENOENT when nothing is mounted at
 * source, EBUSY when target is mounted, ENFILE when the table is full.
 * umount: the file system at `target` is taken away; -1 with ENOENT
 * when nothing is mounted there, EBUSY while a descriptor is open on
 * something it answered. Each says why in k_errno (k_errno.h). */
int k_file_mount(const char *source, const char *target, const char *cwd);
int k_file_umount(const char *target, const char *cwd);
/* ftruncate and truncate: the file of the open description, or the file
 * at `path`, is made `size` bytes long (what the vnode's truncate does,
 * k_vfs.h): -1 when the descriptor is not open for writing, the thing is
 * not a file, or its file system cannot. fsync: 0 when the descriptor is
 * open on a file or a disk (every write already went to it), -1
 * otherwise. Each says why in k_errno (k_errno.h). */
int k_file_truncate(k_pid pid, int fd, uint32_t size);
int k_file_truncate_path(const char *path, const char *cwd, uint32_t size);
int k_file_sync(k_pid pid, int fd);

/* What a path names: *kind is the vnode's kind (k_vfs.h: a device, a
 * file or a directory) and *size a file's bytes (0 for anything else).
 * 0, or -1 when the path does not resolve. */
int k_file_stat(const char *path, const char *cwd, uint32_t *kind, uint32_t *size);
