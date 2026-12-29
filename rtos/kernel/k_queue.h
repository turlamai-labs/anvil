/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * Fixed-capacity queue of pointers.
 *
 * The caller provides the storage so no allocation happens and the capacity
 * is visible where the queue is declared. Senders and receivers each have
 * a wait list; a send wakes one receiver, a receive wakes one sender. A
 * woken side re-checks the condition because a higher-priority task may
 * have won the race.
 */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <rtos/kernel/k_task.h>

typedef struct k_queue {
    void **slots;
    size_t cap;
    size_t head;
    size_t count;
    struct k_task *recv_waiters;
    struct k_task *send_waiters;
} k_queue;

/* `slots` must hold `cap` pointers; both must be non-empty. */
void k_queue_init(k_queue *q, void **slots, size_t cap);

/* Sends at the tail, blocking while full. Returns false on timeout. From an
 * ISR it only succeeds when a slot is free. */
bool k_queue_send(k_queue *q, void *item, uint32_t timeout);

/* Receives from the head, blocking while empty. Stores the pointer in
 * `*item` when it is not NULL. Returns false on timeout. Must not be
 * called from an ISR. */
bool k_queue_recv(k_queue *q, void **item, uint32_t timeout);

size_t k_queue_count(const k_queue *q);
