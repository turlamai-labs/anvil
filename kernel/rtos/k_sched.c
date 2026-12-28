/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * Fixed-priority scheduler with one ready list per priority level.
 *
 * Design notes:
 *  - Ready lists are singly linked; the head of the highest non-empty list is
 *    the next task to run. Round-robin among equal priorities rotates the
 *    running task to the tail when its quantum expires.
 *  - Priority selection is a linear scan over 32 levels. It is O(32) in the
 *    worst case but has no compiler builtins and is easy to reason about;
 *    a bitmap or a clz can replace it later without touching callers.
 *  - No heap: tasks live in a static pool and the caller owns every stack.
 */

#include <hal/hal.h>
#include <kernel/rtos/k_config.h>
#include <kernel/rtos/k_sched.h>

k_task *k_cur;

static k_task *s_ready[K_PRIO_LEVELS];
static uint32_t s_ticks;
static void (*s_tick_hook)(void);

void k_sched_set_tick_hook(void (*fn)(void))
{
    s_tick_hook = fn;
}

static void push_tail(k_task *t)
{
    t->next = NULL;
    k_task **pp = &s_ready[t->prio];
    while (*pp != NULL) {
        pp = &(*pp)->next;
    }
    *pp = t;
}

void k_sched_insert_ready(k_task *t)
{
    push_tail(t);
}

void k_sched_remove(k_task *t)
{
    k_task **pp = &s_ready[t->prio];
    while (*pp != NULL) {
        if (*pp == t) {
            *pp = t->next;
            t->next = NULL;
            return;
        }
        pp = &(*pp)->next;
    }
}

k_task *k_sched_pick(void)
{
    for (uint8_t p = 0; p < K_PRIO_LEVELS; p++) {
        if (s_ready[p] != NULL) {
            return s_ready[p];
        }
    }
    return NULL;
}

void k_sched_preempt_check(void)
{
    k_task *next = k_sched_pick();
    if (next != NULL && (k_cur == NULL || next->prio < k_cur->prio)) {
        hal_context_switch();
    }
}

void k_sched_tick(void)
{
    s_ticks++;

    /* Wake tasks whose deadline has passed. Signed difference handles wrap. */
    k_task *pool = k_task_pool();
    for (uint8_t i = 0; i < k_task_pool_size(); i++) {
        k_task *t = &pool[i];
        if ((int32_t)(s_ticks - t->wake_tick) < 0) {
            continue;
        }
        if (t->state == K_BLOCKED_SLEEP) {
            t->state = K_READY;
            t->slice_ticks = K_SLICE_TICKS;
            push_tail(t);
        } else if (t->state == K_BLOCKED && t->wait_timed) {
            k_wait_timeout(t);
        }
    }

    if (s_tick_hook != NULL) {
        s_tick_hook();
    }

    /* Time slicing: rotate the running task to the tail of its level. */
    if (k_cur != NULL && k_cur->next != NULL && s_ready[k_cur->prio] == k_cur) {
        if (--k_cur->slice_ticks == 0) {
            k_cur->slice_ticks = K_SLICE_TICKS;
            k_sched_remove(k_cur);
            push_tail(k_cur);
            hal_context_switch();
        }
    }

    k_sched_preempt_check();
}

k_task *k_sched_switch(k_task *prev)
{
    if (prev != NULL && prev->state == K_RUNNING) {
        prev->state = K_READY;
    }
    k_task *next = k_sched_pick();
    if (next == NULL) {
        hal_panic("scheduler: no ready task (idle task missing?)");
    }
    next->state = K_RUNNING;
    k_cur = next;
    return next;
}

void k_sched_wake(k_task *t)
{
    t->state = K_READY;
    t->slice_ticks = K_SLICE_TICKS;
    push_tail(t);
    k_sched_preempt_check();
}

void k_sched_reprioritize(k_task *t, uint8_t prio)
{
    if (t->prio == prio) {
        return;
    }
    bool in_ready_list = (t->state == K_READY || t->state == K_RUNNING);
    if (in_ready_list) {
        k_sched_remove(t);
    }
    t->prio = prio;
    if (in_ready_list) {
        push_tail(t);
    }
}

uint32_t k_sched_ticks(void)
{
    return s_ticks;
}
