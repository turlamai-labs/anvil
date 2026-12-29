/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * One file per lesson. Each demo_xxx() creates its objects and tasks; the
 * smoke test in tools/build.rkt asserts the lines each file lists in its
 * header comment. Read them in order: each one uses only what the ones
 * before it introduced.
 */

#pragma once

#define DEMO_STACK_WORDS 256

/* 1. fixed-priority pre-emption and round-robin time slicing */
void demo_sched(void);
/* 2. a semaphore given from an interrupt handler */
void demo_isr(void);
/* 3. a mutex that inherits priority */
void demo_mutex(void);
/* 4. a queue between a producer and a consumer */
void demo_queue(void);
/* 5. an event group: waiting for several bits */
void demo_event(void);
/* 6. a memory pool: blocking until a block is freed */
void demo_pool(void);
/* 7. sleeping without a tick: the idle task stops the tick and wakes on time */
void demo_tickless(void);
/* 8. software timers: callbacks run by one kernel task */
void demo_timer(void);
/* 9. the same kernel through the FreeRTOS API (rtos/compat/freertos) */
void demo_freertos(void);
/* 10. the same kernel through the AUTOSAR OS API (rtos/compat/autosar); starts the scheduler */
__attribute__((noreturn)) void demo_autosar(void);
