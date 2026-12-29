/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * Lesson 1: a fixed-priority pre-emptive scheduler.
 *
 * Three tasks:
 *  - fast (priority 2) and slow (priority 6) sleep and print; fast pre-empts
 *    slow whenever its sleep ends.
 *  - worker (priority 6) never sleeps. It shares slow's level, so the
 *    round-robin quantum lets slow run anyway.
 *
 * Lines the smoke test asserts:
 *   [fast  ] tick=   [slow  ] iteration   [worker] 50M iterations
 */

#include <inttypes.h>

#include <hal/hal.h>
#include <rtos/kernel/k_task.h>

#include <rtos/examples/demos.h>

static uint32_t s_stack_fast[DEMO_STACK_WORDS];
static uint32_t s_stack_slow[DEMO_STACK_WORDS];
static uint32_t s_stack_worker[DEMO_STACK_WORDS];

static void fast_task(void *arg)
{
    (void)arg;
    for (;;) {
        k_printf("[fast  ] tick=%" PRIu32 " ms=%" PRIu32 "\n", k_ticks(), hal_millis());
        k_sleep(500);
    }
}

static void slow_task(void *arg)
{
    (void)arg;
    uint32_t n = 0;
    for (;;) {
        k_printf("[slow  ] iteration %" PRIu32 "\n", n++);
        k_sleep(1500);
    }
}

static void worker_task(void *arg)
{
    (void)arg;
    uint32_t n = 0;
    for (;;) {
        n++;
        if (n == 50000000u) {
            k_printf("[worker] 50M iterations, tick=%" PRIu32 "\n", k_ticks());
            n = 0;
        }
    }
}

void demo_sched(void)
{
    k_task_create("fast", 2, fast_task, NULL, s_stack_fast, DEMO_STACK_WORDS);
    k_task_create("slow", 6, slow_task, NULL, s_stack_slow, DEMO_STACK_WORDS);
    k_task_create("worker", 6, worker_task, NULL, s_stack_worker, DEMO_STACK_WORDS);
}
