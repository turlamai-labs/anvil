/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * Lesson 8: software timers.
 *
 * user (priority 4) arms two timers once the earlier lessons are over: a
 * one-shot that fires after 700 ticks and a timer that repeats every 300
 * ticks. No interrupt and no task exists per timer: the tick marks the
 * ones whose deadline passed and one kernel task, "timer", runs their
 * callbacks in the order they expired. A callback runs in task context,
 * so it may sleep, take a semaphore or stop a timer, here its own.
 *
 * Lines the smoke test asserts:
 *   [timer  ] periodic 1
 *   [timer  ] periodic 2
 *   [timer  ] one-shot fired in task "timer"
 *   [timer  ] periodic 3
 *   [timer  ] periodic stopped from its own callback
 *   [timer  ] all callbacks ran, the idle task slept through them
 */

#include <inttypes.h>

#include <hal/hal.h>
#include <rtos/kernel/k_sem.h>
#include <rtos/kernel/k_task.h>
#include <rtos/kernel/k_timer.h>

#include <rtos/examples/demos.h>

static uint32_t s_stack_user[DEMO_STACK_WORDS];
static k_timer s_once;
static k_timer s_periodic;
static k_sem s_done;
static uint32_t s_runs;

static void on_once(void *arg)
{
    (void)arg;
    k_printf("[timer  ] one-shot fired in task \"%s\"\n", k_current()->name);
    k_sem_give(&s_done);
}

static void on_periodic(void *arg)
{
    (void)arg;
    s_runs++;
    k_printf("[timer  ] periodic %" PRIu32 "\n", s_runs);
    if (s_runs == 3u) {
        k_timer_stop(&s_periodic);
        k_printf("[timer  ] periodic stopped from its own callback\n");
        k_sem_give(&s_done);
    }
}

static void user_task(void *arg)
{
    (void)arg;
    /* After the measurement of lesson 7 (which needs the sleeper to be the
     * only deadline until 5 s). */
    k_sleep(5500);
    k_sem_init(&s_done, 0, 2);
    k_timer_init(&s_once, on_once, NULL);
    k_timer_init(&s_periodic, on_periodic, NULL);

    uint32_t s0;
    uint32_t t0;
    k_idle_stats(&s0, &t0);
    k_timer_start(&s_once, 700, 0);
    k_timer_start(&s_periodic, 200, 300);

    (void)k_sem_take(&s_done, K_WAIT_FOREVER);
    (void)k_sem_take(&s_done, K_WAIT_FOREVER);
    uint32_t s1;
    uint32_t t1;
    k_idle_stats(&s1, &t1);
    k_printf("[timer  ]   idle stops=%" PRIu32 " ticks with the tick stopped=%" PRIu32 "\n",
             s1 - s0, t1 - t0);
    if (s1 - s0 >= 2u) {
        k_printf("[timer  ] all callbacks ran, the idle task slept through them\n");
    } else {
        k_printf("[timer  ] all callbacks ran, but the tick never stopped\n");
    }
}

void demo_timer(void)
{
    k_task_create("user", 4, user_task, NULL, s_stack_user, DEMO_STACK_WORDS);
}
