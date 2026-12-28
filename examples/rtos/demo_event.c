/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * Lesson 5: an event group.
 *
 * event (priority 4) waits three times:
 *  1. for LINK_UP and FRAME together; setter (priority 5) sets them 50 ticks
 *     apart, and only the second set releases the wait.
 *  2. for FRAME or ERROR, whichever comes first; ERROR arrives and FRAME was
 *     consumed by the first wait, so the result is 0x8.
 *  3. for TIMER with a 300-tick timeout; nobody sets it.
 *
 * Lines the smoke test asserts:
 *   [event ] link+frame flags=0x5
 *   [event ] frame-or-error flags=0x8
 *   [event ] wait timed out, flags=0x0
 */

#include <inttypes.h>

#include <hal/hal.h>
#include <kernel/rtos/k_event.h>
#include <kernel/rtos/k_task.h>

#include <examples/rtos/demos.h>

#define EV_LINK_UP 0x01u
#define EV_FRAME   0x04u
#define EV_ERROR   0x08u
#define EV_TIMER   0x10u

static uint32_t s_stack_event[DEMO_STACK_WORDS];
static uint32_t s_stack_setter[DEMO_STACK_WORDS];

static k_event s_event;

static void event_task(void *arg)
{
    (void)arg;
    k_sleep(700);
    /* Link up and a frame, both required; consuming them on exit. */
    uint32_t got = k_event_wait(&s_event, EV_LINK_UP | EV_FRAME, true, true, K_WAIT_FOREVER);
    k_printf("[event ] link+frame flags=0x%" PRIx32 "\n", got);
    /* Whichever of frame or error comes first. */
    got = k_event_wait(&s_event, EV_FRAME | EV_ERROR, false, true, K_WAIT_FOREVER);
    k_printf("[event ] frame-or-error flags=0x%" PRIx32 "\n", got);
    /* Nobody ever sets EV_TIMER: the wait must time out with 0. */
    got = k_event_wait(&s_event, EV_TIMER, false, true, 300);
    k_printf("[event ] wait timed out, flags=0x%" PRIx32 "\n", got);
}

static void setter_task(void *arg)
{
    (void)arg;
    k_sleep(750);
    k_event_set(&s_event, EV_LINK_UP);
    k_sleep(50);
    k_event_set(&s_event, EV_FRAME);
    k_sleep(100);
    k_event_set(&s_event, EV_ERROR);
}

void demo_event(void)
{
    k_event_init(&s_event);
    k_task_create("event", 4, event_task, NULL, s_stack_event, DEMO_STACK_WORDS);
    k_task_create("setter", 5, setter_task, NULL, s_stack_setter, DEMO_STACK_WORDS);
}
