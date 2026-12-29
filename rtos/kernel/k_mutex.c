/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * Mutex with priority inheritance. Two places change the owner's priority:
 * a waiter blocks (raise), and a waiter leaves (lower). Both run under the
 * same critical section as the list change so the owner never runs at a
 * stale priority.
 */

#include <hal/hal.h>
#include <rtos/kernel/k_sched.h>
#include <rtos/kernel/k_mutex.h>
#include <rtos/kernel/k_wait.h>

/* The owner runs at the highest priority among itself and its waiters. */
static void recompute_inheritance(k_mutex *m)
{
    k_task *owner = m->owner;
    if (owner == NULL) {
        return;
    }
    uint8_t p = owner->base_prio;
    for (k_task *w = m->waiters; w != NULL; w = w->wait_next) {
        if (w->prio < p) {
            p = w->prio;
        }
    }
    k_sched_reprioritize(owner, p);
}

void k_mutex_waiter_left(k_mutex *m)
{
    recompute_inheritance(m);
}

void k_mutex_init(k_mutex *m)
{
    m->owner = NULL;
    m->waiters = NULL;
}

bool k_mutex_lock(k_mutex *m, uint32_t timeout)
{
    uint32_t start = k_sched_ticks();
    for (;;) {
        uint32_t left = k_wait_remaining(timeout, start);
        bool crit = hal_critical_enter();
        if (m->owner == NULL) {
            m->owner = k_cur;
            hal_critical_exit(crit);
            return true;
        }
        if (m->owner == k_cur) {
            hal_critical_exit(crit);
            hal_panic("k_mutex_lock: task %s already holds the mutex", k_cur->name);
        }
        if (left == 0) {
            hal_critical_exit(crit);
            return false;
        }
        /* Raise the owner to our priority before we stop being runnable, so
         * it finishes its critical section before anything between our two
         * priorities pre-empts it. */
        if (k_cur->prio < m->owner->prio) {
            k_sched_reprioritize(m->owner, k_cur->prio);
        }
        k_wait_block(&m->waiters, m, K_WAIT_MUTEX, left);
        hal_critical_exit(crit);

        /* Unlock hands ownership to the first waiter before waking it, so a
         * wake with OK means the mutex is ours. */
        return k_cur->wait_result == K_WAIT_OK;
    }
}

bool k_mutex_unlock(k_mutex *m)
{
    bool crit = hal_critical_enter();
    if (m->owner != k_cur) {
        hal_critical_exit(crit);
        return false;
    }
    if (m->waiters == NULL) {
        m->owner = NULL;
    } else {
        m->owner = m->waiters;
        k_wait_wake_one(&m->waiters);
    }
    /* Drop any inherited priority before anything else can run. */
    k_sched_reprioritize(k_cur, k_cur->base_prio);
    recompute_inheritance(m);
    hal_critical_exit(crit);
    return true;
}

bool k_mutex_locked_by_current(const k_mutex *m)
{
    return m->owner == k_cur;
}
