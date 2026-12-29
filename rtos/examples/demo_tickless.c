/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * Lesson 7: sleeping without a tick.
 *
 * sleeper (priority 3) waits until the tasks of the earlier lessons have
 * all ended, then it is the only task with a deadline, so while it sleeps
 * the idle task runs. The idle task asks the scheduler when the next
 * deadline is (300 ticks), has the HAL stop the 1 kHz tick and load SysTick
 * once for that long, and sleeps. One interrupt wakes it: the one-shot at
 * the 300th tick. The idle task counts the ticks that passed while the
 * tick was stopped, hands them to the scheduler in one go, and the sleeper
 * wakes on time. The statistics tell the story: the tick was stopped for
 * every tick of the sleep but at most one per stop (the tick that may fire
 * between the sleeper's call and the idle task's look at the clock).
 *
 * Lines the smoke test asserts:
 *   [tickless] k_sleep(300): the whole sleep passed with the tick stopped
 *   [tickless] timed wait(200): the whole wait passed with the tick stopped
 */

#include <inttypes.h>

#include <hal/hal.h>
#include <rtos/kernel/k_sem.h>
#include <rtos/kernel/k_task.h>

#include <rtos/examples/demos.h>

static uint32_t s_stack_sleeper[DEMO_STACK_WORDS];
static k_sem s_never;

/* Sleeps `ticks` through `sleep` and reports whether the idle task kept the
 * tick stopped for the whole sleep: each stop may lose one tick, the one
 * that fires between the sleeper's call and the idle task's look at the
 * clock, so the ticks stopped plus the stops must cover the sleep. */
static bool slept_in_one_stop(uint32_t ticks, void (*sleep)(uint32_t))
{
    uint32_t s0;
    uint32_t t0;
    k_idle_stats(&s0, &t0);
    sleep(ticks);
    uint32_t s1;
    uint32_t t1;
    k_idle_stats(&s1, &t1);
    k_printf("[tickless]   stops=%" PRIu32 " ticks with the tick stopped=%" PRIu32 " (asked %" PRIu32 ")\n",
             s1 - s0, t1 - t0, ticks);
    return t1 - t0 + (s1 - s0) >= ticks;
}

static void sleep_ticks(uint32_t ticks)
{
    k_sleep(ticks);
}

static void wait_never(uint32_t ticks)
{
    (void)k_sem_take(&s_never, ticks);
}

static void sleeper_task(void *arg)
{
    (void)arg;
    /* Wait until the tasks and alarms of the earlier lessons have all ended
     * (the last AUTOSAR alarm fires at 3.6 s): the measurement needs the
     * sleeper to be the only deadline in the system. */
    k_sleep(4500);
    if (slept_in_one_stop(300, sleep_ticks)) {
        k_printf("[tickless] k_sleep(300): the whole sleep passed with the tick stopped\n");
    } else {
        k_printf("[tickless] k_sleep(300): the tick ran during the sleep\n");
    }

    /* A timed wait on an object nobody gives has a deadline too: the idle
     * task sleeps until the timeout and the wait still times out. */
    k_sem_init(&s_never, 0, 1);
    if (slept_in_one_stop(200, wait_never)) {
        k_printf("[tickless] timed wait(200): the whole wait passed with the tick stopped\n");
    } else {
        k_printf("[tickless] timed wait(200): the tick ran during the wait\n");
    }
}

void demo_tickless(void)
{
    k_task_create("sleeper", 3, sleeper_task, NULL, s_stack_sleeper, DEMO_STACK_WORDS);
}
