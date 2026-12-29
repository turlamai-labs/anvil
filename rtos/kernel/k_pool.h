/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * Fixed-size memory pool.
 *
 * Blocks of one size carved from caller-provided storage. The free list is
 * threaded through the blocks themselves, so there is no side table. An
 * allocation blocks until a block is freed. A block that is not from this
 * pool, or is already free, panics at the call that made the mistake
 * instead of corrupting a list somewhere else later.
 */

#pragma once

#include <stddef.h>
#include <stdint.h>

#include <rtos/kernel/k_task.h>

typedef struct k_mempool {
    void *free_list;    /* first free block; each free block holds the next */
    uint8_t *storage;
    size_t block_size;
    size_t blocks;
    size_t free_count;
    struct k_task *waiters;
} k_mempool;

/* `block_size` must be a multiple of the pointer size and `storage` must be
 * pointer-aligned. */
void k_mempool_init(k_mempool *p, void *storage, size_t block_size, size_t blocks);

/* Takes a block, blocking up to `timeout` ticks while the pool is empty.
 * Returns NULL on timeout. From an ISR only timeout 0 succeeds. */
void *k_mempool_alloc(k_mempool *p, uint32_t timeout);

/* Returns a block and wakes the first waiter. Panics on a block that is not
 * from this pool or is already free. Safe from tasks and ISRs. */
void k_mempool_free(k_mempool *p, void *block);

size_t k_mempool_available(const k_mempool *p);
