/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * Synchronisation primitives: counting semaphores, mutexes with priority
 * inheritance and fixed-capacity queues. Instruction-set independent.
 *
 * Rules every primitive follows:
 *  - Every object is statically allocated by the caller; the kernel never
 *    allocates.
 *  - A wait list is ordered by effective priority; among equal priorities
 *    it is FIFO. Wakeups are therefore deterministic and can be tested.
 *  - Blocking is refused in ISR context (hal_panic). Gives and sends are
 *    safe from ISRs: they never block and only pend a context switch.
 *  - A blocking call re-checks its condition after waking, because a
 *    higher-priority task may have consumed the event first.
 */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <kernel/rtos/k_task.h>

/* Counting semaphore ------------------------------------------------------- */

typedef struct k_sem {
    uint32_t count;
    uint32_t limit;      /* maximum count; a give beyond it panics */
    struct k_task *waiters;
} k_sem;

void k_sem_init(k_sem *s, uint32_t initial, uint32_t limit);

/* Takes one count, blocking up to `timeout` ticks. Returns false on timeout.
 * Must not be called from an ISR. */
bool k_sem_take(k_sem *s, uint32_t timeout);

/* Releases one count, or hands the semaphore straight to the first waiter.
 * Safe from tasks and ISRs. */
void k_sem_give(k_sem *s);

uint32_t k_sem_count(const k_sem *s);

/* Mutex with priority inheritance ------------------------------------------- */

/* Non-recursive: locking a mutex the caller already holds panics. While a
 * higher-priority task waits, the owner runs at the waiter's priority. */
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

/* Fixed-capacity queue of pointers ------------------------------------------- */

/* The caller provides the storage so no allocation happens and the capacity
 * is visible where the queue is declared. */
typedef struct k_queue {
    void **slots;
    size_t cap;
    size_t head;
    size_t count;
    struct k_task *recv_waiters;
    struct k_task *send_waiters;
} k_queue;

void k_queue_init(k_queue *q, void **slots, size_t cap);

/* Sends at the tail, blocking while full. Returns false on timeout.
 * A send never blocks when a slot is free, so it is safe from an ISR only
 * with timeout 0. */
bool k_queue_send(k_queue *q, void *item, uint32_t timeout);

/* Receives from the head, blocking while empty. Returns false on timeout.
 * Must not be called from an ISR. */
bool k_queue_recv(k_queue *q, void **item, uint32_t timeout);

size_t k_queue_count(const k_queue *q);
