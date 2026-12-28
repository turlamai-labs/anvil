/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * RTOS profile entry: boots the board, creates the demo tasks and starts
 * the scheduler.
 *
 * The M2 demo exercises every synchronisation primitive in a deterministic
 * order so the smoke test can assert the sequence of lines:
 *   1. scheduler: two periodic tasks and a CPU-bound task sharing a level
 *   2. semaphore handed over from an interrupt handler (software-pended)
 *   3. mutex with priority inheritance: low holds, high waits, medium must
 *      not run between low's two prints
 *   4. queue: producer/consumer, then a receive that times out
 */

#include <inttypes.h>

#include <hal/hal.h>
#include <kernel/rtos/k_config.h>
#include <kernel/rtos/k_sync.h>
#include <kernel/rtos/k_task.h>
#include <boards/stm32f4/board.h>

#define DEMO_STACK_WORDS 256

static uint32_t s_stack_fast[DEMO_STACK_WORDS];
static uint32_t s_stack_slow[DEMO_STACK_WORDS];
static uint32_t s_stack_worker[DEMO_STACK_WORDS];
static uint32_t s_stack_isr[DEMO_STACK_WORDS];
static uint32_t s_stack_trigger[DEMO_STACK_WORDS];
static uint32_t s_stack_low[DEMO_STACK_WORDS];
static uint32_t s_stack_mid[DEMO_STACK_WORDS];
static uint32_t s_stack_high[DEMO_STACK_WORDS];
static uint32_t s_stack_producer[DEMO_STACK_WORDS];
static uint32_t s_stack_consumer[DEMO_STACK_WORDS];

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

/* 2. Semaphore from an ISR -------------------------------------------------- */

static k_sem s_isr_sem;

static void demo_irq_handler(void)
{
    k_sem_give(&s_isr_sem);
}

static void isr_task(void *arg)
{
    (void)arg;
    uint32_t n = 0;
    for (;;) {
        k_sem_take(&s_isr_sem, K_WAIT_FOREVER);
        k_printf("[isr   ] semaphore from IRQ%u, %" PRIu32 "\n", (unsigned)BOARD_DEMO_IRQ, n++);
    }
}

/* Pends the demo interrupt the way a peripheral assertion would. */
static void trigger_task(void *arg)
{
    (void)arg;
    for (uint32_t i = 0; i < 2; i++) {
        k_sleep(300);
        hal_irq_pend(BOARD_DEMO_IRQ);
    }
}

/* 3. Mutex with priority inheritance --------------------------------------- */

static k_mutex s_mutex;

static void low_task(void *arg)
{
    (void)arg;
    k_sleep(100);   /* let high and medium get into position */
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
    /* Busy until well after low must have released. Without inheritance this
     * task would keep low from running; with it, low pre-empts. */
    uint32_t until = k_ticks() + 400;
    while ((int32_t)(k_ticks() - until) < 0) {
        n++;
    }
    k_printf("[mutex ] medium finished %" PRIu32 " spins\n", n);
}

static void high_task(void *arg)
{
    (void)arg;
    k_sleep(120);
    k_mutex_lock(&s_mutex, K_WAIT_FOREVER);
    k_printf("[mutex ] high holds\n");
    k_mutex_unlock(&s_mutex);
}

/* 4. Queue -------------------------------------------------------------------- */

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

void kmain(void)
{
    hal_irq_disable();
    hal_irq_init();
    hal_board_init();
    k_printf("\n=== anvil / rtos profile ===\n");
    hal_boot_info();
    k_printf("tick=%" PRIu32 " Hz  priorities=%u  quantum=%u ticks\n", hal_tick_hz(),
             K_PRIO_LEVELS, K_SLICE_TICKS);

    k_sem_init(&s_isr_sem, 0, 1);
    hal_irq_attach(BOARD_DEMO_IRQ, demo_irq_handler);
    k_mutex_init(&s_mutex);
    k_queue_init(&s_queue, s_queue_slots, 2);

    /* slow and worker share the lowest level above idle so the CPU-bound
     * worker never starves a demo task that must run at priority 5. */
    k_task_create("fast", 2, fast_task, NULL, s_stack_fast, DEMO_STACK_WORDS);
    k_task_create("slow", 6, slow_task, NULL, s_stack_slow, DEMO_STACK_WORDS);
    k_task_create("worker", 6, worker_task, NULL, s_stack_worker, DEMO_STACK_WORDS);
    k_task_create("isr", 1, isr_task, NULL, s_stack_isr, DEMO_STACK_WORDS);
    k_task_create("trigger", 5, trigger_task, NULL, s_stack_trigger, DEMO_STACK_WORDS);
    k_task_create("low", 5, low_task, NULL, s_stack_low, DEMO_STACK_WORDS);
    k_task_create("mid", 3, mid_task, NULL, s_stack_mid, DEMO_STACK_WORDS);
    k_task_create("high", 1, high_task, NULL, s_stack_high, DEMO_STACK_WORDS);
    k_task_create("producer", 6, producer_task, NULL, s_stack_producer, DEMO_STACK_WORDS);
    k_task_create("consumer", 2, consumer_task, NULL, s_stack_consumer, DEMO_STACK_WORDS);
    k_printf("starting scheduler\n");
    k_start();
}
