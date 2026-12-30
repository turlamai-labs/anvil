/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * POSIX standard symbolic constants and basic I/O (unistd.h), for the
 * programs of the unix profile. A subset, with the subset written here:
 *
 *   open, read, write, close, dup, dup2   files (k_file.h)
 *   lseek                          the position of an open file or disk
 *   ftruncate, truncate, fsync     a file's size (k_file.h)
 *   pipe                           a queue between two descriptors (k_pipe.h)
 *   fork, waitpid, getpid, _exit   processes (k_proc.h)
 *   execv                          a new program with arguments (k_proc.h)
 *   sbrk                           the program's heap (k_proc.h)
 *   sleep                          the kernel's tick (k_proc.h)
 *
 * errno is errno.h's: a call that fails returns -1 and says why there.
 * waitpid writes the child's exit code to *status when status is not
 * NULL and returns the pid (-1 as the pid waits for any child); -1 when
 * the pid is not a child of the caller. sleep takes seconds and returns 0.
 */

#pragma once

#include <stddef.h>
#include <stdint.h>

#include <hal/user.h>
#include <unix/kernel/k_file.h>
#include <unix/kernel/k_proc.h>

#include <fcntl.h>
#include <time.h>

typedef int pid_t;

static inline int open(const char *path, int flags)
{
    return (int)hal_user_syscall(K_SYS_OPEN, (uint32_t)path, (uint32_t)flags, 0u);
}

static inline int close(int fd)
{
    return (int)hal_user_syscall(K_SYS_CLOSE, (uint32_t)fd, 0u, 0u);
}

/* Whence of lseek: from the start, from the current position, from the
 * end (a file's size, a block device's size). */
#define SEEK_SET K_SEEK_SET
#define SEEK_CUR K_SEEK_CUR
#define SEEK_END K_SEEK_END

/* Sets the position of the open file description of fd to offset from
 * whence and returns it; -1 on a bad descriptor, a thing with no position
 * (a pipe, a character device, a directory) or a position before the
 * start. A position past the end is kept. */
static inline long lseek(int fd, long offset, int whence)
{
    return (long)hal_user_syscall(K_SYS_LSEEK, (uint32_t)fd, (uint32_t)offset, (uint32_t)whence);
}

static inline int dup(int fd)
{
    return (int)hal_user_syscall(K_SYS_DUP, (uint32_t)fd, 0u, 0u);
}

/* dup2: newfd refers to what oldfd does (what newfd held is closed). */
static inline int dup2(int oldfd, int newfd)
{
    return (int)hal_user_syscall(K_SYS_DUP2, (uint32_t)oldfd, (uint32_t)newfd, 0u);
}

static inline int read(int fd, void *buf, size_t n)
{
    return (int)hal_user_syscall(K_SYS_READ, (uint32_t)fd, (uint32_t)buf, (uint32_t)n);
}

static inline int write(int fd, const void *buf, size_t n)
{
    return (int)hal_user_syscall(K_SYS_WRITE, (uint32_t)fd, (uint32_t)buf, (uint32_t)n);
}

/* fds[0] reads, fds[1] writes; 0, or -1 when no pipe is free. */
static inline int pipe(int fds[2])
{
    return (int)hal_user_syscall(K_SYS_PIPE, (uint32_t)fds, 0u, 0u);
}

/* Makes the open file `size` bytes long: the bytes past it are gone
 * (-1 with EINVAL when fd is open for reading only, EBADF when it is
 * not open). */
static inline int ftruncate(int fd, long size)
{
    return (int)hal_user_syscall(K_SYS_FTRUNCATE, (uint32_t)fd, (uint32_t)size, 0u);
}

/* The same for the file at `path` (-1 with ENOENT when there is no such
 * file). */
static inline int truncate(const char *path, long size)
{
    return (int)hal_user_syscall(K_SYS_TRUNCATE, (uint32_t)path, (uint32_t)size, 0u);
}

/* 0: every write of the file reached the disk before its write answered
 * (there is nothing buffered to push); -1 with EBADF or EINVAL. */
static inline int fsync(int fd)
{
    return (int)hal_user_syscall(K_SYS_FSYNC, (uint32_t)fd, 0u, 0u);
}

/* 0 in the child, the child's pid in the parent, -1 when the table is
 * full. */
static inline pid_t fork(void)
{
    return (pid_t)hal_user_syscall(K_SYS_FORK, 0u, 0u, 0u);
}

/* Waits for the child `pid` to exit, or for any child when pid is -1;
 * *status gets its exit code when status is not NULL. Returns the
 * child's pid, or -1 when the pid is not a child of the caller (or,
 * for -1, when the caller has no child). With WNOHANG the call never
 * blocks: it returns 0 when the child (any child for -1) still runs. */
#define WNOHANG 1u
static inline pid_t waitpid(pid_t pid, int *status, unsigned options)
{
    if (pid == -1 || options != 0u) {
        uint32_t r = hal_user_syscall(K_SYS_WAITPID, (uint32_t)pid, (uint32_t)status, options);
        return r == 0xFFFFFFFFu ? -1 : (pid_t)r;
    }
    uint32_t code = hal_user_syscall(K_SYS_WAIT, (uint32_t)pid, 0u, 0u);
    if (status != NULL) {
        *status = (int)code;
    }
    return (pid_t)code == -1 ? -1 : pid;
}

/* The environment: the strings "NAME=value" the program started with,
 * a NULL-ended array (set by user_main from r2: there is no C runtime
 * here to do it). A child of fork shares it with its parent's memory;
 * exec passes what it is given, not this array, unless told to. Defined
 * weakly here, so that a program made of more than one file still has
 * one environ. */
char **environ __attribute__((weak));

/* getenv: the value of `name` in the environment (after its '='), NULL
 * when it is not there. */
static inline char *getenv(const char *name)
{
    if (environ == NULL) {
        return NULL;
    }
    for (char **e = environ; *e != NULL; e++) {
        const char *p = name;
        const char *q = *e;
        while (*p != '\0' && *p == *q) {
            p++;
            q++;
        }
        if (*p == '\0' && *q == '=') {
            return (char *)q + 1;
        }
    }
    return NULL;
}

/* execve: replaces the program with the file at `path`, which starts
 * with argv (a NULL-ended array of strings) and envp (another, the
 * environment): user_main(argc, argv, envp) gets them. Returns only on
 * failure, with -1. */
static inline int execve(const char *path, char *const argv[], char *const envp[])
{
    return (int)hal_user_syscall(K_SYS_EXECVE, (uint32_t)path, (uint32_t)argv, (uint32_t)envp);
}

/* execv: execve with the program's own environment. */
static inline int execv(const char *path, char *const argv[])
{
    return execve(path, argv, environ);
}

/* sbrk: moves the program's break by `increment` bytes and returns where
 * it was ((void *)-1 when no page is left). sbrk(0) is the break. */
static inline void *sbrk(intptr_t increment)
{
    return (void *)(uintptr_t)hal_user_syscall(K_SYS_SBRK, (uint32_t)increment, 0u, 0u);
}

static inline pid_t getpid(void)
{
    return (pid_t)hal_user_syscall(K_SYS_GETPID, 0u, 0u, 0u);
}

/* Ends the calling process or thread with the code; never returns. */
static inline __attribute__((noreturn)) void _exit(int code)
{
    hal_user_syscall(HAL_SYS_EXIT, (uint32_t)code, 0u, 0u);
    for (;;) {
    }
}

/* Sleeps `seconds` (at least: nanosleep, time.h, which asks the clock
 * again at every tick); returns 0. */
static inline unsigned sleep(unsigned seconds)
{
    struct timespec req;
    req.tv_sec = (time_t)seconds;
    req.tv_nsec = 0;
    (void)nanosleep(&req, NULL);
    return 0u;
}

/* The working directory (k_proc.h): chdir makes the directory the
 * process's working directory (0) or returns -1 when the path is not a
 * directory. Relative paths of open, exec and the calls below start
 * there. */
static inline int chdir(const char *path)
{
    return (int)hal_user_syscall(K_SYS_CHDIR, (uint32_t)path, 0u, 0u);
}

/* Removes a file (k_ramfs.c); -1 when there is none, when it is a
 * directory, or when a process still has it open (the kernel keeps an
 * open file whole, so it refuses rather than removing the name only). */
static inline int unlink(const char *path)
{
    return (int)hal_user_syscall(K_SYS_UNLINK, (uint32_t)path, 0u, 0u);
}

/* Removes a directory that is empty; -1 when it is not empty or is a
 * file. */
static inline int rmdir(const char *path)
{
    return (int)hal_user_syscall(K_SYS_RMDIR, (uint32_t)path, 0u, 0u);
}

/* link: a second name for a file, in the same file system (the disk file
 * system counts the names of an inode; a file is gone when the last one
 * goes). -1 when the file system has no links or the name is taken. */
static inline int link(const char *existing, const char *path)
{
    return (int)hal_user_syscall(K_SYS_LINK, (uint32_t)existing, (uint32_t)path, 0u);
}

/* symlink: a symbolic link at `path` whose text is `target`. The target
 * is read when something opens the link, relative to the directory the
 * link is in unless it starts with '/'. Only the disk file system has
 * symbolic links: on the RAM file system this returns -1 (ENOENT).
 * -1 when the name is taken or the directory is not there. */
static inline int symlink(const char *target, const char *path)
{
    return (int)hal_user_syscall(K_SYS_SYMLINK, (uint32_t)target, (uint32_t)path, 0u);
}

/* readlink: copies the target of the symbolic link at `path` into `buf`
 * (at most `n` bytes, not terminated) and returns how many were copied.
 * -1 when `path` is not a symbolic link (EINVAL) or is not there. */
static inline int readlink(const char *path, char *buf, unsigned n)
{
    return (int)hal_user_syscall(K_SYS_READLINK, (uint32_t)path, (uint32_t)buf, n);
}