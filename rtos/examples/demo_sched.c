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
 * Every task ends after a few rounds (a task that returns is terminated),
 * so that later lessons start from a quiet system: the tickless lesson
 * needs the CPU to itself to show the idle task sleeping.
 *
 * Lines the smoke test asserts:
 *   [fast  ] tick=   [slow  ] iteration   [worker] 50M iterations
 */

#include <inttypes.h>

#include <hal/hal.h>
#include <rtos/kernel/k_task.h>

#include <rtos/examples/demos.h>

#define FAST_ROUNDS 6     /* six prints, the last at 2.5 s */
#define SLOW_ROUNDS 3     /* three iterations, the last at 3 s */
#define WORKER_ROUNDS 4

static uint32_t s_stack_fast[DEMO_STACK_WORDS];
static uint32_t s_stack_slow[DEMO_STACK_WORDS];
static uint32_t s_stack_worker[DEMO_STACK_WORDS];

static void fast_task(void *arg)
{
    (void)arg;
    for (uint32_t i = 0; i < FAST_ROUNDS; i++) {
        k_printf("[fast  ] tick=%" PRIu32 " ms=%" PRIu32 "\n", k_ticks(), hal_millis());
        k_sleep(500);
    }
}

static void slow_task(void *arg)
{
    (void)arg;
    for (uint32_t i = 0; i < SLOW_ROUNDS; i++) {
        k_printf("[slow  ] iteration %" PRIu32 "\n", i);
        k_sleep(1500);
    }
}

static void worker_task(void *arg)
{
    (void)arg;
    uint32_t n = 0;
    for (uint32_t round = 0; round < WORKER_ROUNDS; round++) {
        n = 0;
        while (n < 50000000u) {
            n++;
        }
        k_printf("[worker] 50M iterations, tick=%" PRIu32 "\n", k_ticks());
    }
}

void demo_sched(void)
{
    k_task_create("fast", 2, fast_task, NULL, s_stack_fast, DEMO_STACK_WORDS);
    k_task_create("slow", 6, slow_task, NULL, s_stack_slow, DEMO_STACK_WORDS);
    k_task_create("worker", 6, worker_task, NULL, s_stack_worker, DEMO_STACK_WORDS);
}
