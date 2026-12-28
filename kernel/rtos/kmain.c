/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * RTOS profile entry: boots the board, creates the demo tasks and starts
 * the scheduler.
 */

#include <inttypes.h>

#include <hal/hal.h>
#include <kernel/rtos/k_config.h>
#include <kernel/rtos/k_task.h>

#define DEMO_STACK_WORDS 256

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

/* Same priority as slow_task: demonstrates round-robin time slicing. */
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

void kmain(void)
{
    hal_irq_disable();
    hal_board_init();
    k_printf("\n=== turlamai-os / rtos profile ===\n");
    hal_boot_info();
    k_printf("tick=%" PRIu32 " Hz  priorities=%u  quantum=%u ticks\n", hal_tick_hz(),
             K_PRIO_LEVELS, K_SLICE_TICKS);
    k_task_create("fast", 2, fast_task, NULL, s_stack_fast, DEMO_STACK_WORDS);
    k_task_create("slow", 4, slow_task, NULL, s_stack_slow, DEMO_STACK_WORDS);
    k_task_create("worker", 4, worker_task, NULL, s_stack_worker, DEMO_STACK_WORDS);
    k_printf("starting scheduler\n");
    k_start();
}
