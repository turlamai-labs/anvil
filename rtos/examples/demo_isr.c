/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * Lesson 2: a semaphore given from an interrupt handler.
 *
 * isr (priority 1) blocks on a semaphore. trigger (priority 5) pends the
 * board's demo interrupt line twice, the way a peripheral assertion would.
 * The handler gives the semaphore; the give never blocks, so it is safe in
 * interrupt context, and isr wakes with the count already in hand.
 *
 * Lines the smoke test asserts:
 *   [isr   ] semaphore from IRQ6, 0
 */

#include <inttypes.h>

#include <hal/hal.h>
#include <rtos/kernel/k_sem.h>
#include <rtos/kernel/k_task.h>

#include <rtos/boards/stm32f4/board.h>
#include <rtos/examples/demos.h>

static uint32_t s_stack_isr[DEMO_STACK_WORDS];
static uint32_t s_stack_trigger[DEMO_STACK_WORDS];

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

void demo_isr(void)
{
    k_sem_init(&s_isr_sem, 0, 1);
    hal_irq_attach(BOARD_DEMO_IRQ, demo_irq_handler);
    k_task_create("isr", 1, isr_task, NULL, s_stack_isr, DEMO_STACK_WORDS);
    k_task_create("trigger", 5, trigger_task, NULL, s_stack_trigger, DEMO_STACK_WORDS);
}
