/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * Lesson 3: a mutex that inherits priority.
 *
 * low (5) takes the mutex and sleeps while holding it. high (1) then
 * blocks on the mutex, which raises low to priority 1. mid (3) starts
 * spinning next; without inheritance mid would keep low from running
 * until its spin ended. With it, low pre-empts mid, and the priority it
 * prints when it releases is high's, not its own.
 *
 * Lines the smoke test asserts:
 *   [mutex ] low holds
 *   [mutex ] low releases at prio=1
 *   [mutex ] high holds
 */

#include <inttypes.h>

#include <hal/hal.h>
#include <kernel/rtos/k_mutex.h>
#include <kernel/rtos/k_task.h>

#include <examples/rtos/demos.h>

static uint32_t s_stack_low[DEMO_STACK_WORDS];
static uint32_t s_stack_mid[DEMO_STACK_WORDS];
static uint32_t s_stack_high[DEMO_STACK_WORDS];

static k_mutex s_mutex;

static void low_task(void *arg)
{
    (void)arg;
    k_sleep(100);   /* let high and mid get into position */
    k_mutex_lock(&s_mutex, K_WAIT_FOREVER);
    k_printf("[mutex ] low holds\n");
    k_sleep(200);
    /* While high waits, low runs at high's priority: 1, not its own 5. */
    k_printf("[mutex ] low releases at prio=%u\n", (unsigned)k_current()->prio);
    k_mutex_unlock(&s_mutex);
    k_printf("[mutex ] low back at prio=%u\n", (unsigned)k_current()->prio);
}

static void mid_task(void *arg)
{
    (void)arg;
    k_sleep(150);
    uint32_t n = 0;
    /* Busy until well after low must have released. */
    uint32_t until = k_ticks() + 400;
    while ((int32_t)(k_ticks() - until) < 0) {
        n++;
    }
    k_printf("[mutex ] mid finished %" PRIu32 " spins\n", n);
}

static void high_task(void *arg)
{
    (void)arg;
    k_sleep(120);
    k_mutex_lock(&s_mutex, K_WAIT_FOREVER);
    k_printf("[mutex ] high holds\n");
    k_mutex_unlock(&s_mutex);
}

void demo_mutex(void)
{
    k_mutex_init(&s_mutex);
    k_task_create("low", 5, low_task, NULL, s_stack_low, DEMO_STACK_WORDS);
    k_task_create("mid", 3, mid_task, NULL, s_stack_mid, DEMO_STACK_WORDS);
    k_task_create("high", 1, high_task, NULL, s_stack_high, DEMO_STACK_WORDS);
}
