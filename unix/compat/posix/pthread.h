/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * Threads (pthread.h), for the programs of the unix profile. A thread
 * is a process that runs in the caller's address space (k_proc.h,
 * K_SYS_THREAD): the kernel schedules it like any process, and the
 * memory it sees is the creator's, which is what a thread is. Its stack
 * is pages the kernel maps for it. The creator waits for it with
 * pthread_join, which is waitpid.
 *
 * The subset: pthread_create, pthread_join, pthread_exit. Not here:
 * detached threads, mutexes and condition variables (no two processes
 * run at once, so a write is never interrupted by another thread's
 * write; a spin lock over a shared variable is what the lesson uses),
 * thread-local storage, pthread_cancel.
 */

#pragma once

#include <hal/user.h>
#include <unix/kernel/k_proc.h>

#include <unistd.h>

typedef pid_t pthread_t;

/* Where a thread starts: the function with its argument, then exit, so
 * a function that returns ends its thread instead of faulting on a
 * return from the entry. */
static inline void pthread_start(void *(*fn)(void *), void *arg)
{
    (void)fn(arg);
    _exit(0);
}

/* Starts a thread running fn(arg); *thread gets its id. Returns 0, or
 * -1 when the process table is full. */
static inline int pthread_create(pthread_t *thread, void *(*fn)(void *), void *arg)
{
    int r = (int)hal_user_syscall(K_SYS_THREAD, (uint32_t)pthread_start, (uint32_t)fn,
                                  (uint32_t)arg);
    if (r < 0) {
        return -1;
    }
    *thread = (pthread_t)r;
    return 0;
}

/* Waits for the thread and gives its exit code to *retval. */
static inline int pthread_join(pthread_t thread, int *retval)
{
    return waitpid(thread, retval, 0u) == -1 ? -1 : 0;
}

static inline __attribute__((noreturn)) void pthread_exit(int code)
{
    _exit(code);
}
