/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * Mutex with priority inheritance.
 *
 * Non-recursive: locking a mutex the caller already holds panics. While a
 * higher-priority task waits, the owner runs at the waiter's priority, so
 * a medium-priority task cannot keep the owner from finishing its critical
 * section. Unlock hands ownership to the first waiter before waking it.
 */

#pragma once

#include <stdbool.h>
#include <stdint.h>

#include <rtos/kernel/k_task.h>

typedef struct k_mutex {
    struct k_task *owner;
    struct k_task *waiters;
} k_mutex;

void k_mutex_init(k_mutex *m);

/* Locks, blocking up to `timeout` ticks. Returns false on timeout. */
bool k_mutex_lock(k_mutex *m, uint32_t timeout);

/* Unlocks. Returns false if the caller is not the owner. Ownership is handed
 * to the first waiter, if any, before this returns. */
bool k_mutex_unlock(k_mutex *m);

bool k_mutex_locked_by_current(const k_mutex *m);

/* Kernel internal (k_wait.c): a waiter timed out, so the owner's inherited
 * priority may drop. */
void k_mutex_waiter_left(k_mutex *m);
