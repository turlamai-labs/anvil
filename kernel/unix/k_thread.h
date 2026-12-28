/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * Kernel threads, unix profile. Instruction-set independent: the HAL
 * makes a thread's first stack frame (hal_ctx_make) and swaps stacks
 * (hal_ctx_switch); this file decides which thread runs next.
 *
 * Cooperative round-robin over a static array, in creation order. A
 * thread runs until it calls k_thread_yield(), k_thread_exit(), or
 * returns from its function (which is a kernel panic: a thread ends with
 * k_thread_exit()). Stacks are caller-provided.
 */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct k_thread k_thread;

/* Creates a thread named `name` running `fn(arg)` on `stack` (which
 * grows down from stack + stack_size). The thread does not run until
 * k_thread_start(). Must be called before k_thread_start(). */
k_thread *k_thread_create(const char *name, void (*fn)(void *), void *arg, void *stack,
                          size_t stack_size);

/* Runs every created thread in round-robin order until all of them have
 * exited, then returns to the caller. The caller is thread 0 for the
 * duration: it runs whenever no other thread is runnable. */
void k_thread_start(void);

/* Gives up the CPU to the next runnable thread; returns false when there
 * is none (the caller keeps running). Must not be called from an
 * interrupt handler. */
bool k_thread_yield(void);

/* Ends the calling thread. Never returns. */
void k_thread_exit(void) __attribute__((noreturn));

/* The running thread. Outside k_thread_start(), thread 0. */
k_thread *k_thread_self(void);
const char *k_thread_name(const k_thread *t);

/* Threads created so far, not counting the caller of k_thread_start(). */
unsigned k_thread_count(void);
