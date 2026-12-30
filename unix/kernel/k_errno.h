/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * errno: the reason a call that failed, failed. A POSIX call answers -1
 * and says why in a word of the program's own, errno, so that -1 can
 * mean "not there" to one caller and "no room" to another. The numbers
 * are the usual ones (Linux's, which are the same on every architecture
 * Linux supports for these).
 *
 * Who writes it. The kernel keeps one word of its own, k_errno, which a
 * kernel function sets (k_errno_set) on the way to answering -1. A
 * system call runs to its end with nothing else between (no
 * preemption inside the kernel), so one word is enough for every
 * process. When the call returns -1 the kernel copies its word into the
 * thread's own block (the page r9 points to, k_proc.h: errno is per
 * thread, as POSIX asks), and a program reads it with no call at all:
 * the compat layer's errno is that word (unix/compat/posix/errno.h).
 * A call that does not answer -1 leaves the thread's errno alone.
 */

#pragma once

#define EPERM 1        /* not allowed */
#define ENOENT 2       /* no such file or directory */
#define ESRCH 3        /* no such process */
#define EIO 5          /* an input or output error */
#define EBADF 9        /* a descriptor that is not open */
#define ECHILD 10      /* no such child */
#define EAGAIN 11      /* no more of a limited thing now: a process slot, a page */
#define ENOMEM 12      /* no memory */
#define EFAULT 14      /* an address the program cannot give */
#define EBUSY 16       /* in use: a file that is open, a directory that is a working directory */
#define EEXIST 17      /* already there */
#define ENOTDIR 20     /* not a directory */
#define EISDIR 21      /* it is a directory */
#define EINVAL 22      /* an argument the call does not take */
#define ENFILE 23      /* the kernel's table of open files is full */
#define EMFILE 24      /* this process has all its descriptors */
#define ENOSPC 28      /* no room on the file system */
#define EROFS 30       /* a read-only file system */
#define ESPIPE 29      /* a seek on a pipe */
#define ENOTEMPTY 39   /* a directory with entries in it */
#define ELOOP 40       /* too many symbolic links were followed */
#define ENAMETOOLONG 36
#define ENOSYS 38      /* a call the kernel does not have */

/* The offset of errno in a thread's block (the page r9 points to). */
#define K_TLS_ERRNO 0u

/* The kernel's one word: set by a kernel function that is about to
 * answer -1, copied into the failing thread's block when the call
 * returns. */
extern int k_errno;

static inline void k_errno_set(int code)
{
    k_errno = code;
}
