/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * POSIX signals (signal.h) for the programs of the unix profile. A
 * subset, with the subset written here:
 *
 *   signal, raise, kill, alarm, sigprocmask
 *
 * The names of the signals are the usual ones (SIGHUP to SIGCHLD) with
 * their usual numbers; a sigset_t is 32 bits. SIG_DFL and SIG_IGN are
 * the default action and "ignore". A handler is a plain function of one
 * int: it runs with every other signal blocked, on the program's own
 * stack, over the point the signal interrupted; when it returns the
 * interrupted code goes on, and a system call it interrupted either
 * finishes with its result or, if it was waiting, is made again. errno
 * is errno.h's: a call that fails returns -1 and says why there.
 *
 * sigprocmask takes SIG_BLOCK, SIG_UNBLOCK or SIG_SETMASK. SIGKILL
 * cannot be caught, blocked or ignored; a signal sent to a process that
 * ignores it is dropped at once. alarm takes seconds and returns the
 * seconds that were left before.
 */

#pragma once

#include <stdint.h>

#include <hal/user.h>
#include <unix/kernel/k_proc.h>

typedef uint32_t sigset_t;
typedef void (*__bellows_handler)(int);

#define SIGHUP 1
#define SIGINT 2
#define SIGQUIT 3
#define SIGKILL 9
#define SIGUSR1 10
#define SIGUSR2 12
#define SIGPIPE 13
#define SIGALRM 14
#define SIGTERM 15
#define SIGCHLD 17
#define SIG_DFL ((__bellows_handler)0)
#define SIG_IGN ((__bellows_handler)1)
#define SIG_BLOCK 0
#define SIG_UNBLOCK 1
#define SIG_SETMASK 2

/* Where a handler returns: the kernel set lr to this, and the sigreturn
 * call puts the interrupted registers back. In the program's own code,
 * because the kernel cannot run in the program's name. */
static inline void __bellows_sigreturn(void)
{
    hal_user_syscall(K_SYS_SIGRETURN, 0u, 0u, 0u);
    for (;;) {
    }
}

static inline __bellows_handler signal(int sig, __bellows_handler handler)
{
    uint32_t r = hal_user_syscall(K_SYS_SIGACTION, (uint32_t)sig, (uint32_t)handler,
                                  (uint32_t)__bellows_sigreturn);
    return r == 0u ? handler : SIG_DFL;
}

static inline int raise(int sig)
{
    uint32_t self = hal_user_syscall(K_SYS_GETPID, 0u, 0u, 0u);
    return (int)hal_user_syscall(K_SYS_KILL, self, (uint32_t)sig, 0u);
}

static inline int kill(int pid, int sig)
{
    return (int)hal_user_syscall(K_SYS_KILL, (uint32_t)pid, (uint32_t)sig, 0u);
}

static inline unsigned alarm(unsigned seconds)
{
    return hal_user_syscall(K_SYS_ALARM, seconds, 0u, 0u);
}

static inline int sigprocmask(int how, const sigset_t *set, sigset_t *old)
{
    uint32_t r = hal_user_syscall(K_SYS_SIGPROCMASK, (uint32_t)how, set ? *set : 0u, 0u);
    if (old) {
        *old = r;
    }
    return 0;
}
