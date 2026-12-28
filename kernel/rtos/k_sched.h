/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * Scheduler internals shared between k_task.c and the hal port layer.
 * Not part of the public API.
 */

#pragma once

#include <kernel/rtos/k_task.h>

/* Currently running task. NULL between k_start() and the first switch. */
extern k_task *k_cur;

/* Ready-list management. Caller holds a critical section or runs in an ISR. */
void k_sched_insert_ready(k_task *t);
void k_sched_remove(k_task *t);
k_task *k_sched_pick(void);

/* Pending a switch if a ready task has higher priority than the current one. */
void k_sched_preempt_check(void);

/* Kernel tick: wakes sleeping tasks and applies time slicing. Called from
 * hal_tick_isr(), so interrupts are already masked. */
void k_sched_tick(void);

/* Port callback from the context switch handler (PendSV on Cortex-M).
 * Receives the task being switched out (NULL on the first switch) and
 * returns the task to switch in. */
k_task *k_sched_switch(k_task *prev);

/* Current tick count. */
uint32_t k_sched_ticks(void);

/* Static task pool, defined in k_task.c. Used by the tick to find sleeping
 * tasks. */
k_task *k_task_pool(void);
uint8_t k_task_pool_size(void);
