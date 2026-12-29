/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * Implementation notes are next to the code they explain.
 */

#include <inttypes.h>

#include <hal/hal.h>
#include <rtos/kernel/k_config.h>
#include <rtos/kernel/k_event.h>
#include <rtos/kernel/k_mutex.h>
#include <rtos/kernel/k_pool.h>
#include <rtos/kernel/k_queue.h>
#include <rtos/kernel/k_sched.h>
#include <rtos/kernel/k_sem.h>
#include <rtos/kernel/k_wait.h>

void k_wait_insert(k_task **head, k_task *t)
{
    k_task **pp = head;
    while (*pp != NULL && (*pp)->prio <= t->prio) {
        pp = &(*pp)->wait_next;
    }
    t->wait_next = *pp;
    *pp = t;
}

void k_wait_remove(k_task **head, k_task *t)
{
    k_task **pp = head;
    while (*pp != NULL) {
        if (*pp == t) {
            *pp = t->wait_next;
            t->wait_next = NULL;
            return;
        }
        pp = &(*pp)->wait_next;
    }
}

void k_wait_wake_one(k_task **head)
{
    k_task *t = *head;
    if (t == NULL) {
        return;
    }
    *head = t->wait_next;
    t->wait_next = NULL;
    t->wait_obj = NULL;
    t->wait_kind = K_WAIT_NONE;
    t->wait_result = K_WAIT_OK;
    k_sched_wake(t);
}

void k_wait_block(k_task **head, void *obj, k_wait_kind kind, uint32_t timeout)
{
    if (hal_in_isr()) {
        hal_panic("blocking call (kind %u) from ISR context", (unsigned)kind);
    }
    k_task *t = k_cur;
    t->wait_obj = obj;
    t->wait_kind = kind;
    t->wait_result = K_WAIT_OK;
    t->wait_timed = (timeout != K_WAIT_FOREVER);
    if (t->wait_timed) {
        t->wake_tick = k_sched_ticks() + timeout;
    }
    t->state = K_BLOCKED;
    k_sched_remove(t);
    k_wait_insert(head, t);
    hal_context_switch();
}

uint32_t k_wait_remaining(uint32_t timeout, uint32_t start)
{
    if (timeout == K_WAIT_FOREVER) {
        return K_WAIT_FOREVER;
    }
    uint32_t elapsed = k_sched_ticks() - start;
    return (elapsed >= timeout) ? 0 : timeout - elapsed;
}

void k_wait_timeout(k_task *t)
{
    switch (t->wait_kind) {
    case K_WAIT_SEM: {
        k_sem *s = t->wait_obj;
        k_wait_remove(&s->waiters, t);
        break;
    }
    case K_WAIT_MUTEX: {
        k_mutex *m = t->wait_obj;
        k_wait_remove(&m->waiters, t);
        k_mutex_waiter_left(m);
        break;
    }
    case K_WAIT_QUEUE_SEND: {
        k_queue *q = t->wait_obj;
        k_wait_remove(&q->send_waiters, t);
        break;
    }
    case K_WAIT_QUEUE_RECV: {
        k_queue *q = t->wait_obj;
        k_wait_remove(&q->recv_waiters, t);
        break;
    }
    case K_WAIT_EVENT: {
        k_event *e = t->wait_obj;
        k_wait_remove(&e->waiters, t);
        t->wait_flags = 0;
        break;
    }
    case K_WAIT_POOL: {
        k_mempool *p = t->wait_obj;
        k_wait_remove(&p->waiters, t);
        break;
    }
    default:
        hal_panic("k_wait_timeout: task %s is not waiting", t->name ? t->name : "?");
    }
    t->wait_obj = NULL;
    t->wait_kind = K_WAIT_NONE;
    t->wait_result = K_WAIT_TIMED_OUT;
    k_sched_wake(t);
}
