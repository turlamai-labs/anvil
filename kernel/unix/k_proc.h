/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * Processes for the unix profile. A process is a user program with an
 * address space of its own: one level-1 table (hal/mmu.h), sections
 * handed out from a fixed arena, an entry point and a stack. The kernel
 * runs one process at a time; a system call is the only way a process
 * reaches the kernel, and fork, wait and exit are system calls.
 *
 * Scheduling is cooperative and nested: fork runs the child at once, to
 * its exit, and only then does the parent's fork return with the child's
 * id. Nothing pre-empts a process (the RTOS profile does; see
 * docs/HISTORY.md), so the order of the lesson's lines is the order of
 * the calls.
 *
 * The address space is copied, not shared (no copy-on-write yet): every
 * section the parent has is copied into a section of the child's own,
 * which is what makes the child's writes invisible to the parent.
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

/* System call numbers of this file, for the kernel's side of the trap
 * (k_proc_syscall) and for the programs (examples/unix). HAL_SYS_EXIT
 * (hal/user.h) stays the HAL's. */
#define K_SYS_FORK 10u
#define K_SYS_WAIT 11u
#define K_SYS_GETPID 12u
/* exec: replaces the calling process with the file at the path (a0),
 * which starts with a1 in r0. Never returns to the caller on success. */
#define K_SYS_EXEC 13u
/* Files (k_file.h): a path and three descriptors' worth of operations. */
#define K_SYS_OPEN 20u
#define K_SYS_READ 21u
#define K_SYS_WRITE 22u
#define K_SYS_CLOSE 23u

/* Where processes live in physical memory: 1 MB sections handed out
 * from this arena (32 of them, tracked in one 32-bit word), which is
 * also the file system's and a later heap's. The kernel image must stay
 * below it (boards/virt/virt.ld). */
#define K_PROC_ARENA_PA 0x41000000u
#define K_PROC_ARENA_END 0x43000000u

/* The one stack every process starts with: one section at this user
 * address; the program runs with sp at its top. */
#define K_PROC_STACK_VA 0x00200000u
#define K_PROC_SECTION 0x100000u

/* The next free 1 MB section of the arena; hal_panic when full. */
uint32_t k_proc_section_alloc(void);

/* Gives a section back. */
void k_proc_section_free(uint32_t pa);

/* Loads the file at `path` (k_vfs.h) as a new process named after the
 * file, which starts with `arg` in r0, and returns its id (0 when the
 * table is full or the file is not loadable). The process does not run
 * until k_proc_run(). */
k_pid k_proc_spawn(const char *path, uint32_t arg);

/* Runs `pid` and every process it forks, until `pid` exits; returns
 * its exit code (the fault flag says whether it faulted). A child is
 * run inside its parent's fork and is gone (reaped or zombie) by the
 * time the parent continues. */
int k_proc_run(k_pid pid, uint32_t *exit_code, bool *faulted);

/* Kernel side of the system calls above: answers `nr` (arguments a0, a1)
 * and stores the program's r0 in *result. Returns false when `nr` is not
 * one of this file's numbers, so the caller can try its own. fork never
 * returns to the caller: it continues as the child (hal_user_ctx_load)
 * and comes back through k_proc_run when the child exits. */
bool k_proc_syscall(uint32_t nr, uint32_t a0, uint32_t *result);

/* The running process (K_PID_NONE outside k_proc_run). */
k_pid k_proc_current(void);

/* exec: replaces the running process's program with the file at `path`,
 * which starts with `arg` in r0, and continues it (never returns) at
 * that program's first instruction. Returns -1, leaving the program
 * running, when the path is not a loadable ELF. */
int k_proc_exec(const char *path, uint32_t arg);

/* Marks a zombie's slot free and gives its sections back. */
void k_proc_reap(k_pid pid);
