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
 * Mutual exclusion and waiting are built here over the one thing the
 * kernel offers for it, the futex (K_SYS_FUTEX_WAIT, K_SYS_FUTEX_WAKE):
 * the kernel compares a word in the program's memory with a value and
 * sleeps the caller until a wake of that word, and nothing more. A
 * mutex is a word taken with an atomic exchange, slept on when taken;
 * a condition variable is a counter the waiter remembers, slept on
 * until a signal moves it. Both are in the program's memory, so they
 * work between threads of one process (one address space) and need no
 * kernel object.
 *
 * The subset: pthread_create, pthread_join, pthread_exit, pthread_self,
 * pthread_detach, mutexes (lock, unlock, trylock, init, destroy),
 * condition variables (wait, signal, broadcast, init, destroy). Not
 * here: detach as a thread attribute, recursive or error-checking
 * mutexes, a timed wait, thread-local storage, pthread_cancel,
 * pthread_kill.
 */

#pragma once

#include <hal/user.h>
#include <unix/kernel/k_proc.h>

#include <unistd.h>

typedef pid_t pthread_t;

/* The calling thread's id: a thread is a process (K_SYS_GETPID). */
static inline pthread_t pthread_self(void)
{
    return (pthread_t)getpid();
}

/* Detaches the thread: when it ends nobody collects it, its pages go
 * back at once, and pthread_join never finds it (-1, ECHILD). The
 * thread may be the caller itself. 0, or -1 (ESRCH: no such thread
 * here; EINVAL: not a thread). */
static inline int pthread_detach(pthread_t thread)
{
    return (int)hal_user_syscall(K_SYS_DETACH, (uint32_t)thread, 0u, 0u);
}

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

/* The futex calls the two below are made of. futex_wait sleeps until a
 * futex wake of `addr` unless *addr is not `val` any more (-1 then, at
 * once); the kernel does not take the word, so a caller that was woken
 * must look at the word again. futex_wake wakes up to `n` waiters and
 * returns how many it woke. */
static inline int futex_wait(volatile uint32_t *addr, uint32_t val)
{
    return (int)hal_user_syscall(K_SYS_FUTEX_WAIT, (uint32_t)addr, val, 0u);
}

static inline int futex_wake(volatile uint32_t *addr, int n)
{
    return (int)hal_user_syscall(K_SYS_FUTEX_WAKE, (uint32_t)addr, (uint32_t)n, 0u);
}

/* A mutex: 0 free, 1 held. The exchange takes it in one instruction
 * the other threads cannot interleave with; a thread that finds it
 * held waits on the word. The unlock puts 0 and wakes one waiter, which
 * takes the word in its turn (it may lose it to a thread that came by
 * just then: that thread did the exchange, not the wait). A waiter
 * woken without the word being free waits again; a waiter whose word
 * changed under it is told so by the kernel and looks again. */
typedef struct {
    volatile uint32_t locked;
} pthread_mutex_t;

typedef struct {
    int unused;
} pthread_mutexattr_t;

#define PTHREAD_MUTEX_INITIALIZER {0u}

static inline int pthread_mutex_init(pthread_mutex_t *m, const pthread_mutexattr_t *attr)
{
    (void)attr;
    m->locked = 0u;
    return 0;
}

static inline int pthread_mutex_destroy(pthread_mutex_t *m)
{
    (void)m;
    return 0;
}

static inline int pthread_mutex_trylock(pthread_mutex_t *m)
{
    return (__atomic_exchange_n(&m->locked, 1u, __ATOMIC_ACQUIRE) == 0u) ? 0 : -1;
}

static inline int pthread_mutex_lock(pthread_mutex_t *m)
{
    while (__atomic_exchange_n(&m->locked, 1u, __ATOMIC_ACQUIRE) != 0u) {
        (void)futex_wait(&m->locked, 1u);
    }
    return 0;
}

static inline int pthread_mutex_unlock(pthread_mutex_t *m)
{
    __atomic_store_n(&m->locked, 0u, __ATOMIC_RELEASE);
    (void)futex_wake(&m->locked, 1);
    return 0;
}

/* A condition variable: a counter a signal moves. A waiter reads the
 * counter, frees the mutex, and waits for the counter to change (so a
 * signal that came between the read and the wait is seen as a changed
 * word: the kernel answers -1 and the waiter goes on); on waking it
 * takes the mutex again. broadcast moves the counter once and wakes
 * every waiter. The wake may come without the condition being true
 * (another waiter was first, or the signal was for another condition):
 * the caller always waits in a loop around its own condition, as POSIX
 * asks. */
typedef struct {
    volatile uint32_t seq;
} pthread_cond_t;

typedef struct {
    int unused;
} pthread_condattr_t;

#define PTHREAD_COND_INITIALIZER {0u}

static inline int pthread_cond_init(pthread_cond_t *c, const pthread_condattr_t *attr)
{
    (void)attr;
    c->seq = 0u;
    return 0;
}

static inline int pthread_cond_destroy(pthread_cond_t *c)
{
    (void)c;
    return 0;
}

static inline int pthread_cond_wait(pthread_cond_t *c, pthread_mutex_t *m)
{
    uint32_t seen = c->seq;
    (void)pthread_mutex_unlock(m);
    (void)futex_wait(&c->seq, seen);
    return pthread_mutex_lock(m);
}

static inline int pthread_cond_signal(pthread_cond_t *c)
{
    __atomic_add_fetch(&c->seq, 1u, __ATOMIC_RELEASE);
    (void)futex_wake(&c->seq, 1);
    return 0;
}

static inline int pthread_cond_broadcast(pthread_cond_t *c)
{
    __atomic_add_fetch(&c->seq, 1u, __ATOMIC_RELEASE);
    (void)futex_wake(&c->seq, 0x7fffffff);
    return 0;
}
