/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * Processes for the unix profile. A process is a user program with an
 * address space of its own: one level-1 table (hal/mmu.h) mapping 4 KB
 * pages handed out from a fixed arena (k_page.h), an entry point and a stack. The kernel
 * runs one process at a time; a system call is the only way a process
 * reaches the kernel, and fork, wait, yield and exit are system calls.
 *
 * Scheduling (k_proc.c) is round robin over the RUNNING processes, in
 * one loop (k_proc_run): the loop picks the next one, switches to its
 * table and enters it (hal_user_enter_ctx); when the program comes back
 * to the kernel the loop looks at why. A process that gives up the CPU
 * (yield, wait for a child that still runs) is BLOCKED until what it
 * waits for happens; a process that runs for K_PROC_QUOTA_TICKS ticks
 * is preempted at the next tick interrupt (hal_user_preempt), which is
 * what the lines "preempted at tick" in the lesson show. A process
 * never runs while the kernel is in a system call for another one, so
 * kernel data needs no locks here yet.
 *
 * After a fork the parent's and the child's pages are the same
 * physical memory, mapped read-only in both tables (copy on write,
 * M8): the first write from either side faults, and the kernel copies
 * just that page for the writer (hal_user_fault). The child's writes
 * are invisible to the parent; the text is never copied.
 */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <hal/mmu.h>

typedef unsigned k_pid;
#define K_PID_NONE 0u
/* Process ids run from 1; 0 is "no process". The table is static. */
#define K_MAX_PROCS 8u
/* A process runs for this many ticks before the scheduler takes the CPU
 * away from it at the next tick interrupt. */
#define K_PROC_QUOTA_TICKS 2u

/* The kernel's tick (call from the tick interrupt): counts the running
 * process's slice and the ticks since boot. */
void k_proc_tick(void);

/* Ticks since the kernel's first tick. */
uint32_t k_proc_ticks(void);

/* Tickless idle: how many times the tick was stopped because nothing ran
 * (`*stops`) and how many ticks passed that way (`*ticks`); the rest of
 * the time the tick ran and woke the kernel every period. */
void k_proc_idle_stats(uint32_t *stops, uint32_t *ticks);

/* System call numbers of this file, for the kernel's side of the trap
 * (k_proc_syscall) and for the programs (unix/examples). HAL_SYS_EXIT
 * (hal/user.h) stays the HAL's. */
#define K_SYS_FORK 10u
#define K_SYS_WAIT 11u
#define K_SYS_GETPID 12u
/* exec: replaces the calling process with the file at the path (a0),
 * which starts with a1 in r0. Never returns to the caller on success. */
#define K_SYS_EXEC 13u
/* exec with arguments and an environment: a0 is the path, a1 a user
 * address holding the argument strings' addresses and a2 one holding the
 * environment's, each one more than its strings and ending with a NULL
 * (0 for none); the new program starts with the count in r0 and the
 * address of its array on its stack in r1, the address of the
 * environment's array in r2 (k_proc_execve). */
#define K_SYS_EXECVE 29u
/* waitpid: a0 is the child's id or K_PID_ANY (any child of the
 * caller), a1 a user address to write the exit code to (0 for none);
 * returns the child's id, or -1 when it is not a child of the caller.
 * Blocks until the child has exited. */
#define K_SYS_WAITPID 30u
#define K_PID_ANY 0xffffffffu
/* At most this many arguments of this many bytes each (a longer one is
 * cut); the array and the strings live on the new program's stack. */
#define K_PROC_ARG_MAX 8u
#define K_PROC_ARG_BYTES 64u
/* At most this many environment strings, of the same length. */
#define K_PROC_ENV_MAX 8u
/* sbrk: a0 is a signed increment of the program's break; returns the
 * break before the change, or -1 when the pages cannot be had. */
#define K_SYS_SBRK 32u
/* The scheduler (k_proc.c): ticks since boot, and giving up the CPU
 * until the scheduler's next turn. */
#define K_SYS_TICKS 14u
#define K_SYS_YIELD 15u
/* Files (k_file.h): a path, flags and three descriptors' worth of
 * operations. */
#define K_SYS_OPEN 20u
#define K_SYS_READ 21u
#define K_SYS_WRITE 22u
#define K_SYS_CLOSE 23u
/* dup (k_file.h). */
#define K_SYS_DUP 24u
/* A pipe's two descriptors, written to a0 (an int[2] in the program);
 * k_pipe.h. */
#define K_SYS_PIPE 28u
/* The kernel's tick is K_PROC_TICKS_PER_SECOND ticks; sleep (a0 ticks)
 * blocks the process until the tick comes round. */
#define K_SYS_SLEEP 25u
/* Anonymous memory (a0 bytes) at the process's next free address, zeroed;
 * 0 on failure. */
#define K_SYS_MMAP 26u
/* A thread (a process in the caller's address space) started at a0 with
 * a1 and a2 in r0 and r1; returns its id, which wait collects unless
 * the thread is detached (K_SYS_DETACH). */
#define K_SYS_THREAD 27u
#define K_PROC_TICKS_PER_SECOND 10u

/* Signals. A signal is a number from 1 to 31; each process has a set of
 * pending ones, a set it blocks and, per number, what happens on
 * delivery: the default action (0: terminate, except SIGCHLD which is
 * ignored), ignore (1), or the address of a handler. The handler runs
 * on the process's own stack with the number in r0, with lr set to a
 * trampoline the program provides (sigaction), and returns into that
 * trampoline, which makes the sigreturn call: the interrupted context
 * is then restored, with the r0 the interrupted call had or will have. */
#define K_SIG_HUP 1u
#define K_SIG_INT 2u
#define K_SIG_QUIT 3u
#define K_SIG_KILL 9u
#define K_SIG_USR1 10u
#define K_SIG_USR2 12u
#define K_SIG_PIPE 13u
#define K_SIG_ALRM 14u
#define K_SIG_TERM 15u
#define K_SIG_CHLD 17u
#define K_SIG_MAX 31u
#define K_SIG_DFL 0u
#define K_SIG_IGN 1u
/* kill: a0 is the process (0: every process but the caller), a1 the
 * signal; -1 when the number or the process is not valid. SIGKILL
 * cannot be caught, blocked or ignored. */
#define K_SYS_KILL 33u
/* sigaction: a0 the signal, a1 the handler (K_SIG_DFL or K_SIG_IGN or
 * an address), a2 the address of the trampoline in the program. (34 is
 * select, k_file.h.) */
#define K_SYS_SIGACTION 35u
/* sigreturn: the trampoline's call; restores the interrupted context.
 * Never returns to the caller. */
#define K_SYS_SIGRETURN 36u
/* sigprocmask: a0 how (0: replace the blocked set, 1: add to it, 2:
 * remove from it), a1 the set; returns the set before. */
#define K_SYS_SIGPROCMASK 37u
/* alarm: a0 seconds; the signal SIGALRM is sent to the caller when they
 * have passed (0 cancels). Returns the seconds that were left before. */
#define K_SYS_ALARM 38u

/* The directory calls (k_file.h; the file system is k_ramfs.c). Each
 * takes a path in a0, relative to the calling process's working
 * directory; each returns 0 or -1. mkdir makes a directory; chdir makes
 * it the working directory (a directory it must be; fork copies it, exec
 * keeps it); unlink removes a file nobody has open; rmdir removes an
 * empty directory. */
#define K_SYS_MKDIR 39u
#define K_SYS_CHDIR 40u
#define K_SYS_UNLINK 41u
#define K_SYS_RMDIR 42u
/* stat: a0 a path, a1 the address of two words in the program, the kind
 * of the entry (k_vfs.h: 1 a device, 2 a file, 3 a directory) and a
 * file's size (0 otherwise). Returns 0, or -1 when the path does not
 * resolve (the two words are then not written). */
#define K_SYS_STAT 43u
/* lseek: a0 a descriptor, a1 a signed offset, a2 whence (k_file.h:
 * K_SEEK_SET, K_SEEK_CUR, K_SEEK_END). Returns the new position as the
 * result (the code writes it to a0 of the program), or -1 on a bad
 * descriptor or a thing with no position. */
#define K_SYS_LSEEK 44u
/* rename: a0 the path of an entry, a1 the path it takes (both in one
 * file system; what the second names is removed first, by the rules of
 * k_vfs_rename_fn). An open file may be renamed: a descriptor holds the
 * file, not the name. Returns 0, or -1 when the file system refuses. */
#define K_SYS_RENAME 45u
/* link: a0 the path of a file, a1 a new name for it in the same file
 * system (a second directory entry naming the same inode). Returns 0,
 * or -1 when the first is not a file, the two are not in one file
 * system, the file system has no links or the name is taken. */
#define K_SYS_LINK 46u
/* mmap of a file: a0 a descriptor of a readable file, a1 the length in
 * bytes (rounded up to pages), a2 the offset in the file (a multiple
 * of the page size) with bit 31 set for a shared mapping. The pages
 * are read from the file when first touched. Returns the address of the
 * first page, or -1 on a bad descriptor, a file that cannot be read
 * through its vnode (a pipe, a device), a misaligned offset, or when
 * the space has no mapping record left (K_SPACE_FMAPS, 4). */
#define K_SYS_MMAPFILE 47u
/* munmap: a0 an address, a1 a length in bytes. Every page in the range is
 * unmapped and given back; a shared file mapping that starts at the
 * address is written back to the file first (what it had at the end of
 * the mapping is not made longer). Returns 0, or -1 when no page of the
 * range was mapped. */
#define K_SYS_MUNMAP 48u
/* futex wait: a0 the address of a 4-byte word in the caller's memory (a
 * multiple of 4), a1 the value the caller saw there. The caller is
 * suspended until a futex wake of that address in the same address space
 * chooses it; then the call is made again (k_proc_wake) and answers 0.
 * -1 at once when the word is not a1 any more: the caller's view of the
 * word was out of date. The kernel only ever compares the word: a lock
 * or a condition variable is built in the program over this (pthread.h). */
#define K_SYS_FUTEX_WAIT 49u
/* futex wake: a0 the address, a1 how many waiters to wake at most.
 * Returns how many were woken. */
#define K_SYS_FUTEX_WAKE 50u

/* A file's size (answered by the file layer, k_file.h). ftruncate: a0 a
 * descriptor open for writing, a1 the size. truncate: a0 a path, a1
 * the size. fsync: a0 a descriptor. Each answers 0 or -1 (with errno,
 * k_errno.h). */
#define K_SYS_FTRUNCATE 51u
#define K_SYS_TRUNCATE 52u
#define K_SYS_FSYNC 53u

/* Detaches the thread a0 (k_proc_detach): when it ends nobody collects
 * it, its pages go back at once and wait never finds it. 0, or -1
 * (ESRCH: no such thread here; EINVAL: not a thread). */
#define K_SYS_DETACH 54u

/* Makes a symbolic link at a1 whose text is a0 (k_file_symlink): 0, or
 * -1 (EEXIST, ENOENT: see k_file.h). */
#define K_SYS_SYMLINK 55u

/* Copies the target of the link at a0 into the user buffer a1 (a2 bytes,
 * not terminated) and returns its length; -1 when a0 does not name a
 * symbolic link (EINVAL) or is not there (ENOENT). */
#define K_SYS_READLINK 56u

/* As K_SYS_STAT on the thing a0 names, a symbolic link itself and not
 * what it names (k_file_stat_link): two words to a1, or -1. */
#define K_SYS_LSTAT 57u

/* The clock: milliseconds since boot (hal_millis), which every clock is
 * here (the board has no time of day). gettimeofday writes two words to
 * a0 (seconds, microseconds); clock_gettime, for a0 0 (real time) or 1
 * (monotonic), writes two words to a1 (seconds, nanoseconds), -1 with
 * EINVAL for another clock. */
#define K_SYS_GETTIMEOFDAY 58u
#define K_SYS_CLOCK_GETTIME 59u

/* Sleeps the calling process for the time in the two words at a0
 * (seconds, nanoseconds), at least that long and at most a tick more:
 * the tickless kernel sleeps to the next tick and asks the clock again.
 * 0, with two zero words (the time left) written to a1 when it is not
 * 0; -1 (EFAULT) for a null request. */
#define K_SYS_NANOSLEEP 60u

/* Mounts the file system at the mount point a0 at the mount point a1
 * too (k_file_mount): 0, or -1 (EINVAL, ENOENT, EBUSY, ENFILE). */
#define K_SYS_MOUNT 61u

/* Takes the file system at the mount point a0 away (k_file_umount):
 * 0, or -1 (ENOENT when nothing is mounted there, EBUSY while a
 * descriptor is open on it). */
#define K_SYS_UMOUNT 62u

/* The working directory of process `pid`, a clean absolute path ("/"
 * for a process that was never given one, and for a bad pid). */
const char *k_proc_cwd(k_pid pid);

/* Makes `cwd` (a clean absolute path, as k_file_chdir writes it) the
 * working directory of the running process. */
void k_proc_set_cwd(const char *cwd);

/* Sends `sig` to process `pid` from inside the kernel (SIGPIPE from the
 * pipe). SIGKILL makes the process runnable at once so that the kernel
 * ends it; any other signal waits for the process to run again. */
void k_proc_signal(k_pid pid, uint32_t sig);

/* Where a process's anonymous memory starts and where thread stacks do;
 * each grows upward, one allocation after the other. */
#define K_PROC_MMAP_VA 0x30000000u
#define K_PROC_THREAD_STACK_VA 0x40000000u
#define K_PROC_THREAD_STACK_PAGES 4u

/* The one stack every process starts with: this many pages at this user
 * address (64 KB); the program runs with sp at its top. */
#define K_PROC_STACK_VA 0x00200000u
#define K_PROC_STACK_PAGES 16u
#define K_PROC_STACK_TOP (K_PROC_STACK_VA + K_PROC_STACK_PAGES * 0x1000u)

/* A thread's own block: one page the kernel maps for every thread, the
 * process itself and each of its threads, at an address of its own (the
 * page under the process's stack for the process, the page under a
 * thread's stack for the thread), and puts in r9 when the thread
 * starts (r9 is the AAPCS platform register, reserved for this with
 * -ffixed-r9). What is per thread goes in it: errno, at K_TLS_ERRNO
 * (k_errno.h). A program reads errno through r9 with no call: the
 * kernel writes the word there when a call answers -1. */
#define K_PROC_TLS_VA (K_PROC_STACK_VA - 0x1000u)

/* Loads the file at `path` (k_vfs.h) as a new process named after the
 * file, which starts with `arg` in r0, and returns its id (0 when the
 * table is full or the file is not loadable). The process does not run
 * until k_proc_run(). */
k_pid k_proc_spawn(const char *path, uint32_t arg);

/* Runs `pid` and every process it forks, round robin, until no process
 * can run (every one of them has exited or blocks for a child that no
 * longer runs); returns `pid`'s exit code (the fault flag says whether
 * it faulted). Children that exit are zombies until the parent waits
 * for them or k_proc_reap() frees them. */
int k_proc_run(k_pid pid, uint32_t *exit_code, bool *faulted);

/* Kernel side of the system calls above: answers `nr` (arguments a0, a1)
 * and stores the program's r0 in *result. Returns false when `nr` is not
 * one of this file's numbers, so the caller can try its own. fork maps
 * the parent's pages into the child, read-only in both (copy on
 * write), copies the parent's registers into the child (r0 = 0) and
 * returns the child's id to the parent; the child runs at its turn.
 * yield and wait (for a child that still runs) do not return to the
 * caller: they suspend the process and the scheduler's loop continues
 * (hal_user_resume). */
bool k_proc_syscall(uint32_t nr, uint32_t a0, uint32_t a1, uint32_t a2, uint32_t *result);

/* Called with every system call's result when the call is about to
 * return: a result of -1 copies the kernel's reason (k_errno.h) into the
 * running thread's errno; anything else leaves the thread's errno as it
 * was. Clears the kernel's word for the next call. */
void k_proc_call_result(int32_t result);

/* The running process (K_PID_NONE outside k_proc_run). */
k_pid k_proc_current(void);

/* Blocks the calling process where it is, inside a system call, until
 * k_proc_wake names it (k_pipe.h is the first user). When it is woken
 * the call is not resumed where it stopped but made again from its
 * start: the trap instruction runs again with the same registers
 * (hal_user_ctx_restart), the kernel sees the same call and answers it
 * again, this time with what the process waited for. So only a call
 * that may be repeated may block: a read on a pipe, a write to one.
 * Never returns. */
void k_proc_block(void) __attribute__((noreturn));

/* As k_proc_block, and when `tick` is not 0 the process is also made
 * RUNNING again when the kernel's tick count reaches it (k_proc_tick):
 * the call is made again and k_proc_timed_out (below) says why. The
 * first to happen wins; the other does nothing then. Never returns. */
void k_proc_block_until(uint32_t tick) __attribute__((noreturn));

/* Whether the running process was made RUNNING by the tick out of a
 * call blocked with a time limit (k_proc_block_until) rather than by
 * what it waited for; true once per call that ran out of time. */
bool k_proc_timed_out(void);

/* Makes a process blocked by k_proc_block RUNNING again; nothing for
 * one that waits for a child or for the end of a sleep. Called from
 * the kernel for another process (the writer that made bytes for the
 * reader); the scheduler's loop runs the woken one at its turn. */
void k_proc_wake(k_pid pid);

/* exec: replaces the running process's program with the file at `path`,
 * which starts with `arg` in r0, and suspends the process so that the
 * scheduler's loop runs it at its turn (never returns to the caller).
 * Returns -1, leaving the program running, when the path is not a
 * loadable ELF. */
int k_proc_exec(const char *path, uint32_t arg);

/* exec with arguments and an environment: the file at `path` replaces the
 * running process's program; the strings whose user addresses the
 * NULL-ended array at the user address `argv` holds are copied onto the
 * new program's stack, and so are those of `envp` (0 for none); it starts
 * with the arguments' count in r0, the address of their array (on its
 * stack) in r1 and the address of the environment's array in r2. The same
 * never-returns / -1 contract as k_proc_exec. */
int k_proc_execve(const char *path, uint32_t argv, uint32_t envp);

/* The program's break: the end of its data, where sbrk's memory starts.
 * Moves it by `delta` bytes (either way; pages are mapped or given back
 * whole), returns where it was, or -1 when there are no pages. Threads
 * of one process share the break, as they share the memory. */
int32_t k_proc_sbrk(int32_t delta);

/* Marks a zombie's slot free and gives its pages back. */
void k_proc_reap(k_pid pid);

/* The kernel is about to write n bytes of the running program's memory
 * for it (k_user_out): a page shared since a fork is copied first (copy
 * on write), as the program's own write would have been. Call before the
 * copy, with the user address. */
void k_proc_user_writable(uint32_t va, uint32_t n);
