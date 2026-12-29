/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * Software timers: a callback that runs some ticks later, without a task
 * of its own and without an interrupt per timer.
 *
 * The rule this file adds on top of k_sched.c: a timer is a deadline with
 * a callback attached. The tick marks expired timers; a single kernel task
 * (the timer task, "timer") runs their callbacks, one at a time, in the
 * order they expired. So a callback runs in task context: it may use the
 * blocking primitives, and whatever it does delays the callbacks behind
 * it. An expired timer counts as a deadline for the tickless idle, so the
 * idle task never sleeps past one.
 */

#pragma once

#include <stdbool.h>
#include <stdint.h>

typedef struct k_timer {
    void (*fn)(void *);         /* called from the timer task when the timer expires */
    void *arg;
    uint32_t period;            /* 0: one-shot; otherwise the timer repeats every `period` ticks */
    uint32_t fire_tick;         /* deadline while running */
    struct k_timer *next;       /* link in the running list */
    struct k_timer *due_next;   /* link in the expired list (a periodic timer is in both) */
    uint8_t running;            /* in the running list, waiting for fire_tick */
    uint8_t due;                /* expired; its callback is queued for the timer task */
} k_timer;

/* Initialises a timer that calls fn(arg). The timer is not running. */
void k_timer_init(k_timer *t, void (*fn)(void *), void *arg);

/* Arms the timer to fire `ticks` from now (0 fires at the next tick) and
 * to repeat every `period` ticks afterwards (0: one-shot). Starting a
 * running timer restarts it. Safe from tasks and interrupt handlers. */
void k_timer_start(k_timer *t, uint32_t ticks, uint32_t period);

/* Stops the timer. A callback already queued for an expiry is not run.
 * Safe from tasks, interrupt handlers and timer callbacks. */
void k_timer_stop(k_timer *t);

/* True while the timer is armed. */
bool k_timer_running(const k_timer *t);

/* --- kernel internals, called from k_sched.c with interrupts masked --- */

/* Ticks left until the earliest running timer fires; 1 once it has fired;
 * 0 when no timer runs. */
uint32_t k_timer_next(void);

/* Marks every timer whose deadline has passed and hands it to the timer
 * task. Called by the tick after the deadline pass over the tasks. */
void k_timer_tick(void);

/* Creates the timer task. Called from k_start() before the idle task, so
 * the idle task stays the last entry of the pool. */
void k_timer_task_create(void);
