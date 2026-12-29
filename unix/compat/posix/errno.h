/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * errno (errno.h), for the programs of the unix profile.
 *
 * errno is the reason a call that failed, failed: the call answers -1
 * and the program looks at errno. The numbers are in k_errno.h, which
 * the kernel uses too: one list for both sides.
 *
 * Where it is. errno is a word in the thread's own block, the page the
 * kernel maps for every thread (the process itself and each of its
 * threads) and points at with r9 when the thread starts (the programs
 * are compiled with -ffixed-r9, so r9 is never used for anything
 * else). The kernel writes the word there when a call answers -1; a
 * program reads it with no call at all, and may write it (errno = 0
 * before a call whose failure is one of several answers is the usual
 * use). It is per thread, as POSIX asks: two threads that fail at the
 * same time see their own reasons.
 *
 * Also here: __errno_location (the address of the word, what a C
 * library's errno macro expands to), strerror (the text for a number)
 * and perror (the text, with the program's own words, on stderr).
 */

#pragma once

#include <stddef.h>
#include <stdint.h>

#include <hal/user.h>
#include <unix/kernel/k_errno.h>

#include <unistd.h>

/* r9: the thread's block. The register is the AAPCS platform register,
 * reserved for this by -ffixed-r9 in the build. */
register char *__tls __asm__("r9");

#define errno (*(int *)__tls)

static inline int *__errno_location(void)
{
    return (int *)__tls;
}

/* The text for an errno number: a short one, in the style of a C
 * library's, for the numbers the kernel answers; "unknown error" for
 * any other. */
static inline const char *strerror(int code)
{
    switch (code) {
    case EPERM:
        return "operation not permitted";
    case ENOENT:
        return "no such file or directory";
    case ESRCH:
        return "no such process";
    case EIO:
        return "input/output error";
    case EBADF:
        return "bad file descriptor";
    case ECHILD:
        return "no child processes";
    case EAGAIN:
        return "resource temporarily unavailable";
    case ENOMEM:
        return "cannot allocate memory";
    case EFAULT:
        return "bad address";
    case EBUSY:
        return "device or resource busy";
    case EEXIST:
        return "file exists";
    case ENOTDIR:
        return "not a directory";
    case EISDIR:
        return "is a directory";
    case EINVAL:
        return "invalid argument";
    case ENFILE:
        return "too many open files in system";
    case EMFILE:
        return "too many open files";
    case ENAMETOOLONG:
        return "file name too long";
    case ENOSPC:
        return "no space left on device";
    case EROFS:
        return "read-only file system";
    case ESPIPE:
        return "illegal seek";
    case ENOSYS:
        return "function not implemented";
    case ENOTEMPTY:
        return "directory not empty";
    default:
        return "unknown error";
    }
}

/* Writes "s: reason" (s when it is not NULL and not empty, then the
 * text for errno) and a newline to stderr (descriptor 2). A program has
 * no string library, so the length is counted here. */
static inline size_t errno_text_len(const char *s)
{
    size_t n = 0u;
    while (s[n] != '\0') {
        n++;
    }
    return n;
}

static inline void perror(const char *s)
{
    const char *why = strerror(errno);
    if (s != NULL && s[0] != '\0') {
        (void)write(2, s, errno_text_len(s));
        (void)write(2, ": ", 2u);
    }
    (void)write(2, why, errno_text_len(why));
    (void)write(2, "\n", 1u);
}
