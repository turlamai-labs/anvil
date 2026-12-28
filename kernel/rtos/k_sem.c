/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * Counting semaphore. The header explains the hand-over rule; the code is
 * the shortest of the primitives and the right one to read first.
 */

#include <inttypes.h>

#include <hal/hal.h>
#include <kernel/rtos/k_sched.h>
#include <kernel/rtos/k_sem.h>
#include <kernel/rtos/k_wait.h>

void k_sem_init(k_sem *s, uint32_t initial, uint32_t limit)
{
    if (limit == 0 || initial > limit) {
        hal_panic("k_sem_init: initial %" PRIu32 " > limit %" PRIu32, initial, limit);
    }
    s->count = initial;
    s->limit = limit;
    s->waiters = NULL;
}

bool k_sem_take(k_sem *s, uint32_t timeout)
{
    uint32_t start = k_sched_ticks();
    for (;;) {
        uint32_t left = k_wait_remaining(timeout, start);
        bool crit = hal_critical_enter();
        if (s->count > 0) {
            s->count--;
            hal_critical_exit(crit);
            return true;
        }
        if (left == 0) {
            hal_critical_exit(crit);
            return false;
        }
        k_wait_block(&s->waiters, s, K_WAIT_SEM, left);
        hal_critical_exit(crit);

        /* A give hands the semaphore to the waiter without touching count,
         * so a wake is final: either we hold it or the deadline passed. */
        return k_cur->wait_result == K_WAIT_OK;
    }
}

void k_sem_give(k_sem *s)
{
    bool crit = hal_critical_enter();
    if (s->waiters != NULL) {
        k_wait_wake_one(&s->waiters);
    } else if (s->count < s->limit) {
        s->count++;
    } else {
        hal_critical_exit(crit);
        hal_panic("k_sem_give: count %" PRIu32 " already at limit %" PRIu32, s->count, s->limit);
    }
    hal_critical_exit(crit);
}

uint32_t k_sem_count(const k_sem *s)
{
    return s->count;
}
