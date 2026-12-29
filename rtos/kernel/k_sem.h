/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * Counting semaphore.
 *
 * A semaphore counts, or hands itself to the first waiter. A give from an
 * interrupt handler is safe because it never blocks: it wakes the waiter
 * and pends the switch exception. Because the count is handed over rather
 * than incremented, a wake is final: the waiter either holds it or its
 * deadline passed.
 */

#pragma once

#include <stdbool.h>
#include <stdint.h>

#include <rtos/kernel/k_task.h>

typedef struct k_sem {
    uint32_t count;
    uint32_t limit;      /* maximum count; a give beyond it panics */
    struct k_task *waiters;
} k_sem;

/* `initial` must not exceed `limit`; a limit of 1 makes a binary semaphore. */
void k_sem_init(k_sem *s, uint32_t initial, uint32_t limit);

/* Takes one count, blocking up to `timeout` ticks. Returns false on timeout.
 * Must not be called from an ISR. */
bool k_sem_take(k_sem *s, uint32_t timeout);

/* Releases one count, or hands the semaphore straight to the first waiter.
 * Safe from tasks and ISRs. */
void k_sem_give(k_sem *s);

uint32_t k_sem_count(const k_sem *s);
