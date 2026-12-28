/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * Lesson 4: a queue between a producer and a consumer.
 *
 * The queue holds two pointers. The producer sends three; the third send
 * blocks until the consumer (priority 2, so it pre-empts the producer on
 * every wake) has taken one. The consumer then waits 200 ticks for a
 * fourth item that never comes.
 *
 * Lines the smoke test asserts:
 *   [queue ] got 10, queued=0
 *   [queue ] receive timed out
 */

#include <inttypes.h>

#include <hal/hal.h>
#include <kernel/rtos/k_queue.h>
#include <kernel/rtos/k_task.h>

#include <examples/rtos/demos.h>

static uint32_t s_stack_producer[DEMO_STACK_WORDS];
static uint32_t s_stack_consumer[DEMO_STACK_WORDS];

static k_queue s_queue;
static void *s_queue_slots[2];

static void producer_task(void *arg)
{
    (void)arg;
    static const uint32_t items[] = {10, 20, 30};
    for (size_t i = 0; i < sizeof(items) / sizeof(items[0]); i++) {
        if (!k_queue_send(&s_queue, (void *)(uintptr_t)items[i], K_WAIT_FOREVER)) {
            k_printf("[queue ] send failed\n");
            return;
        }
        k_printf("[queue ] sent %" PRIu32 "\n", items[i]);
    }
}

static void consumer_task(void *arg)
{
    (void)arg;
    for (;;) {
        void *item = NULL;
        if (k_queue_recv(&s_queue, &item, 200)) {
            k_printf("[queue ] got %u, queued=%u\n", (unsigned)(uintptr_t)item,
                     (unsigned)k_queue_count(&s_queue));
        } else {
            k_printf("[queue ] receive timed out\n");
            return;
        }
    }
}

void demo_queue(void)
{
    k_queue_init(&s_queue, s_queue_slots, 2);
    k_task_create("producer", 6, producer_task, NULL, s_stack_producer, DEMO_STACK_WORDS);
    k_task_create("consumer", 2, consumer_task, NULL, s_stack_consumer, DEMO_STACK_WORDS);
}
