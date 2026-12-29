/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * Software timers. The header explains the rule; this is the code.
 *
 * Two lists: the running timers, unordered, each with its deadline, and
 * the expired ones, in the order the tick found them. The tick moves a
 * timer from the first to the second and signals the timer task through a
 * semaphore, which is the lesson-2 mechanism and nothing more.
 */

#include <inttypes.h>

#include <hal/hal.h>
#include <rtos/kernel/k_config.h>
#include <rtos/kernel/k_sched.h>
#include <rtos/kernel/k_sem.h>
#include <rtos/kernel/k_timer.h>

static k_timer *s_running;
static k_timer *s_due_head;
static k_timer *s_due_tail;
static k_sem s_due_sem;
static uint32_t s_timer_stack[K_TIMER_STACK_WORDS];

void k_timer_init(k_timer *t, void (*fn)(void *), void *arg)
{
    if (fn == NULL) {
        hal_panic("k_timer_init: no callback");
    }
    t->fn = fn;
    t->arg = arg;
    t->period = 0;
    t->fire_tick = 0;
    t->next = NULL;
    t->due_next = NULL;
    t->running = 0;
    t->due = 0;
}

void k_timer_start(k_timer *t, uint32_t ticks, uint32_t period)
{
    bool crit = hal_critical_enter();
    if (!t->running) {
        t->running = 1;
        t->next = s_running;
        s_running = t;
    }
    t->period = period;
    t->due = 0;
    t->fire_tick = k_sched_ticks() + (ticks == 0u ? 1u : ticks);
    hal_critical_exit(crit);
}

static void unlink_running(k_timer *t)
{
    k_timer **pp = &s_running;
    while (*pp != NULL) {
        if (*pp == t) {
            *pp = t->next;
            t->next = NULL;
            return;
        }
        pp = &(*pp)->next;
    }
}

void k_timer_stop(k_timer *t)
{
    bool crit = hal_critical_enter();
    if (t->running) {
        unlink_running(t);
        t->running = 0;
    }
    t->due = 0;
    hal_critical_exit(crit);
}

bool k_timer_running(const k_timer *t)
{
    return t->running != 0;
}

uint32_t k_timer_next(void)
{
    uint32_t best = 0;
    uint32_t now = k_sched_ticks();
    for (k_timer *t = s_running; t != NULL; t = t->next) {
        int32_t left = (int32_t)(t->fire_tick - now);
        if (left <= 0) {
            return 1;
        }
        if (best == 0u || (uint32_t)left < best) {
            best = (uint32_t)left;
        }
    }
    return best;
}

static void queue_due(k_timer *t)
{
    t->due = 1;
    t->due_next = NULL;
    if (s_due_tail == NULL) {
        s_due_head = t;
    } else {
        s_due_tail->due_next = t;
    }
    s_due_tail = t;
    k_sem_give(&s_due_sem);
}

void k_timer_tick(void)
{
    uint32_t now = k_sched_ticks();
    k_timer **pp = &s_running;
    while (*pp != NULL) {
        k_timer *t = *pp;
        if ((int32_t)(now - t->fire_tick) < 0) {
            pp = &t->next;
            continue;
        }
        if (t->period == 0u) {
            *pp = t->next;
            t->next = NULL;
            t->running = 0;
        } else {
            /* A periodic timer keeps its phase: the next deadline is a
             * whole number of periods after the last one, also when the
             * tick passed several periods at once. */
            while ((int32_t)(now - t->fire_tick) >= 0) {
                t->fire_tick += t->period;
            }
            pp = &t->next;
        }
        queue_due(t);
    }
}

static void timer_entry(void *arg)
{
    (void)arg;
    for (;;) {
        (void)k_sem_take(&s_due_sem, K_WAIT_FOREVER);
        k_timer *t;
        bool crit = hal_critical_enter();
        t = s_due_head;
        if (t != NULL) {
            s_due_head = t->due_next;
            if (s_due_head == NULL) {
                s_due_tail = NULL;
            }
            t->due_next = NULL;
            t->due = 0;
        }
        hal_critical_exit(crit);
        /* Stopped between the tick and here: the callback is not run. */
        if (t != NULL) {
            t->fn(t->arg);
        }
    }
}

void k_timer_task_create(void)
{
    /* The count mirrors the expired list, which is as long as there are
     * timers; the limit is therefore never reached. */
    k_sem_init(&s_due_sem, 0, UINT32_MAX);
    (void)k_task_create("timer", K_TIMER_PRIO, timer_entry, NULL, s_timer_stack, K_TIMER_STACK_WORDS);
}
