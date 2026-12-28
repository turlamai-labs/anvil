/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * Wait lists: the one mechanism every blocking primitive in this kernel
 * is built from. Internal to kernel/rtos; nothing outside this directory
 * includes this header.
 *
 * A task that blocks leaves the ready list and joins exactly one object's
 * wait list. The object's wake path moves it back. A deadline moves it back
 * with a timeout result. That is the whole model; the primitives in
 * k_sem.c, k_mutex.c, k_queue.c, k_event.c and k_pool.c only decide when to
 * call k_wait_block and whom to wake.
 */

#pragma once

#include <stdbool.h>
#include <stdint.h>

#include <kernel/rtos/k_task.h>

/* Inserts before the first waiter of lower priority: highest effective
 * priority first, FIFO among equals, so wakeups are deterministic. */
void k_wait_insert(k_task **head, k_task *t);

/* Unlinks `t` from the list. */
void k_wait_remove(k_task **head, k_task *t);

/* Removes the first waiter and makes it ready with K_WAIT_OK. */
void k_wait_wake_one(k_task **head);

/* Blocks the current task on `*head` for `obj`, with a deadline of
 * `timeout` ticks from now. The caller holds a critical section and keeps
 * holding it across the switch. Refuses to run from an ISR. */
void k_wait_block(k_task **head, void *obj, k_wait_kind kind, uint32_t timeout);

/* Ticks left of a timeout that started at `start`; 0 once it has passed.
 * K_WAIT_FOREVER passes through unchanged. */
uint32_t k_wait_remaining(uint32_t timeout, uint32_t start);

/* Deadline handling for every object kind. The tick calls this with
 * interrupts masked. Returns the task to the ready list with
 * K_WAIT_TIMED_OUT after unlinking it from its object. */
void k_wait_timeout(k_task *t);
