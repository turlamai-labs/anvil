/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * Fixed-capacity queue of pointers. A ring of `cap` slots: items go in at
 * (head + count) and come out at head.
 */

#include <hal/hal.h>
#include <kernel/rtos/k_queue.h>
#include <kernel/rtos/k_sched.h>
#include <kernel/rtos/k_wait.h>

void k_queue_init(k_queue *q, void **slots, size_t cap)
{
    if (slots == NULL || cap == 0) {
        hal_panic("k_queue_init: no storage");
    }
    q->slots = slots;
    q->cap = cap;
    q->head = 0;
    q->count = 0;
    q->recv_waiters = NULL;
    q->send_waiters = NULL;
}

bool k_queue_send(k_queue *q, void *item, uint32_t timeout)
{
    uint32_t start = k_sched_ticks();
    for (;;) {
        uint32_t left = k_wait_remaining(timeout, start);
        bool crit = hal_critical_enter();
        if (q->count < q->cap) {
            q->slots[(q->head + q->count) % q->cap] = item;
            q->count++;
            k_wait_wake_one(&q->recv_waiters);
            hal_critical_exit(crit);
            return true;
        }
        if (left == 0 || hal_in_isr()) {
            hal_critical_exit(crit);
            return false;
        }
        k_wait_block(&q->send_waiters, q, K_WAIT_QUEUE_SEND, left);
        hal_critical_exit(crit);
        /* A receiver woke us because a slot opened; re-check, since a
         * higher-priority sender may have filled it first. */
    }
}

bool k_queue_recv(k_queue *q, void **item, uint32_t timeout)
{
    uint32_t start = k_sched_ticks();
    for (;;) {
        uint32_t left = k_wait_remaining(timeout, start);
        bool crit = hal_critical_enter();
        if (q->count > 0) {
            if (item != NULL) {
                *item = q->slots[q->head];
            }
            q->head = (q->head + 1) % q->cap;
            q->count--;
            k_wait_wake_one(&q->send_waiters);
            hal_critical_exit(crit);
            return true;
        }
        if (left == 0) {
            hal_critical_exit(crit);
            return false;
        }
        k_wait_block(&q->recv_waiters, q, K_WAIT_QUEUE_RECV, left);
        hal_critical_exit(crit);
        if (k_cur->wait_result != K_WAIT_OK) {
            return false;
        }
        /* A sender woke us; re-check in case the item was taken first. */
    }
}

size_t k_queue_count(const k_queue *q)
{
    return q->count;
}
