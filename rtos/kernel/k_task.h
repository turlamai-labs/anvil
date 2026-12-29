/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * RTOS public API. Instruction-set independent: the port layer in hal/
 * provides the context switch and calls back into k_sched_switch().
 */

#pragma once

#include <stddef.h>
#include <stdint.h>

#define K_PRIO_HIGHEST 0
#define K_PRIO_LOWEST (K_PRIO_LEVELS - 1)

typedef enum {
    K_UNUSED = 0,
    K_READY,
    K_RUNNING,
    K_BLOCKED_SLEEP,
    K_BLOCKED,          /* waiting on a synchronisation object (see wait_kind) */
} k_state;

/* What a K_BLOCKED task is waiting on. k_wait.c dispatches on these. */
typedef enum {
    K_WAIT_NONE = 0,
    K_WAIT_SEM,
    K_WAIT_MUTEX,
    K_WAIT_QUEUE_SEND,
    K_WAIT_QUEUE_RECV,
    K_WAIT_EVENT,
    K_WAIT_POOL,
} k_wait_kind;

/* Outcome of a blocking call. */
#define K_WAIT_OK 0u
#define K_WAIT_TIMED_OUT 1u

/* Pass as a timeout to block without a deadline. */
#define K_WAIT_FOREVER UINT32_MAX

typedef struct k_task {
    /* Saved stack pointer. Must stay the first field: hal/arm-m/port.S
     * stores it with a zero-offset store. */
    uint32_t *sp;
    uint8_t prio;         /* effective priority, 0 = highest */
    uint8_t base_prio;    /* assigned priority (priority inheritance may raise prio) */
    uint8_t state;        /* k_state */
    uint8_t slice_ticks;  /* remaining quantum for round-robin */
    uint32_t wake_tick;   /* deadline for K_BLOCKED_SLEEP and timed waits */
    uint8_t wait_kind;    /* k_wait_kind while K_BLOCKED */
    uint8_t wait_timed;   /* nonzero when the wait has a deadline */
    uint8_t wait_result;  /* K_WAIT_OK or K_WAIT_TIMED_OUT after the wait */
    uint8_t wait_all;     /* event group: require every wanted bit */
    uint8_t wait_clear;   /* event group: consume the bits before resuming */
    uint32_t wait_flags;  /* event group: bits wanted while waiting, bits received after */
    const char *name;
    struct k_task *next;       /* link in the ready list of its priority */
    struct k_task *wait_next;  /* link in the wait list of one object */
    void *wait_obj;            /* the object whose wait list holds this task */
} k_task;

/* Creates a task with a caller-provided stack. Safe to call before k_start()
 * and from running tasks. Returns NULL and panics if the table is full. */
k_task *k_task_create(const char *name, uint8_t prio, void (*entry)(void *), void *arg,
                      uint32_t *stack, size_t stack_words);

/* Starts the scheduler. Never returns: the calling stack is abandoned and
 * every task runs on its own PSP. */
void k_start(void) __attribute__((noreturn));

/* Gives up the CPU to the next ready task of equal or higher priority. */
void k_yield(void);

/* Sleeps for the given number of kernel ticks. 0 is equivalent to k_yield(). */
void k_sleep(uint32_t ticks);

/* Kernel tick counter since boot (wraps after ~49 days at 1 kHz). Counted
 * while tasks run and, in whole ticks, while the idle task sleeps. */
uint32_t k_ticks(void);

/* Tickless idle statistics: how many times the idle task stopped the tick
 * to sleep (interrupts masked, through hal_tick_sleep) and how many ticks
 * passed while it was stopped. The difference across a sleep shows what
 * the sleep cost: the ticks stopped plus the stops cover the sleep, and
 * each stop stands for one wake-up instead of one interrupt per tick. */
void k_idle_stats(uint32_t *sleeps, uint32_t *ticks_asleep);

/* Currently running task. NULL before k_start(). */
k_task *k_current(void);

/* Terminates the calling task. Called automatically if a task entry returns. */
void k_task_exit(void) __attribute__((noreturn));
