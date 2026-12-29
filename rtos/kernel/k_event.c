/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * Event group. The one subtlety: a release records the result and clears
 * the consumed bits before waking the waiter, so the wake is final and the
 * same set cannot release a second waiter for the same bits.
 */

#include <hal/hal.h>
#include <rtos/kernel/k_event.h>
#include <rtos/kernel/k_sched.h>
#include <rtos/kernel/k_wait.h>

static bool satisfied(const k_event *e, const k_task *t)
{
    uint32_t hit = e->flags & t->wait_flags;
    return t->wait_all ? (hit == t->wait_flags) : (hit != 0);
}

void k_event_init(k_event *e)
{
    e->flags = 0;
    e->waiters = NULL;
}

static void release(k_event *e, k_task *t)
{
    uint32_t got = e->flags & t->wait_flags;
    if (t->wait_clear) {
        e->flags &= ~got;
    }
    k_wait_remove(&e->waiters, t);
    t->wait_obj = NULL;
    t->wait_kind = K_WAIT_NONE;
    t->wait_result = K_WAIT_OK;
    t->wait_flags = got;
    k_sched_wake(t);
}

void k_event_set(k_event *e, uint32_t flags)
{
    flags &= K_EVENT_ALL_MASK;
    if (flags == 0) {
        return;
    }
    bool crit = hal_critical_enter();
    e->flags |= flags;
    /* Walk a snapshot of the list because release unlinks entries. */
    k_task *t = e->waiters;
    while (t != NULL) {
        k_task *next = t->wait_next;
        if (satisfied(e, t)) {
            release(e, t);
        }
        t = next;
    }
    hal_critical_exit(crit);
}

void k_event_clear(k_event *e, uint32_t flags)
{
    bool crit = hal_critical_enter();
    e->flags &= ~flags;
    hal_critical_exit(crit);
}

uint32_t k_event_wait(k_event *e, uint32_t flags, bool all, bool clear_on_exit, uint32_t timeout)
{
    flags &= K_EVENT_ALL_MASK;
    if (flags == 0) {
        hal_panic("k_event_wait: no bits requested");
    }
    uint32_t start = k_sched_ticks();
    for (;;) {
        uint32_t left = k_wait_remaining(timeout, start);
        bool crit = hal_critical_enter();
        uint32_t hit = e->flags & flags;
        if (all ? (hit == flags) : (hit != 0)) {
            if (clear_on_exit) {
                e->flags &= ~hit;
            }
            hal_critical_exit(crit);
            return hit;
        }
        if (left == 0) {
            hal_critical_exit(crit);
            return 0;
        }
        k_cur->wait_flags = flags;
        k_cur->wait_all = all;
        k_cur->wait_clear = clear_on_exit;
        k_wait_block(&e->waiters, e, K_WAIT_EVENT, left);
        hal_critical_exit(crit);

        /* A release records the bits before waking us, so the wait is final:
         * wait_flags holds the answer or the deadline passed. */
        return k_cur->wait_result == K_WAIT_OK ? k_cur->wait_flags : 0;
    }
}

uint32_t k_event_get(const k_event *e)
{
    return e->flags;
}
