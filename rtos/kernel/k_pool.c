/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * Fixed-size memory pool. Allocation pops the head of the free list; a free
 * pushes. Ownership and double-free checks are linear scans, which is fine
 * for the small pools an RTOS uses.
 */

#include <hal/hal.h>
#include <rtos/kernel/k_pool.h>
#include <rtos/kernel/k_sched.h>
#include <rtos/kernel/k_wait.h>

static bool owns(const k_mempool *p, const void *block)
{
    uintptr_t b = (uintptr_t)block;
    uintptr_t s = (uintptr_t)p->storage;
    return b >= s && b < s + p->blocks * p->block_size && (b - s) % p->block_size == 0;
}

void k_mempool_init(k_mempool *p, void *storage, size_t block_size, size_t blocks)
{
    if (storage == NULL || blocks == 0) {
        hal_panic("k_mempool_init: no storage");
    }
    /* A free block holds the next pointer in its first word. */
    if (block_size < sizeof(void *) || block_size % sizeof(void *) != 0 ||
        (uintptr_t)storage % sizeof(void *) != 0) {
        hal_panic("k_mempool_init: block size or storage alignment invalid");
    }
    p->free_list = NULL;
    p->storage = storage;
    p->block_size = block_size;
    p->blocks = blocks;
    p->free_count = 0;
    p->waiters = NULL;
    /* Push from the end so the first alloc returns the first block. */
    for (size_t i = blocks; i > 0; i--) {
        k_mempool_free(p, (uint8_t *)storage + (i - 1) * block_size);
    }
}

void *k_mempool_alloc(k_mempool *p, uint32_t timeout)
{
    uint32_t start = k_sched_ticks();
    for (;;) {
        uint32_t left = k_wait_remaining(timeout, start);
        bool crit = hal_critical_enter();
        if (p->free_list != NULL) {
            void *b = p->free_list;
            p->free_list = *(void **)b;
            p->free_count--;
            hal_critical_exit(crit);
            return b;
        }
        if (left == 0 || hal_in_isr()) {
            hal_critical_exit(crit);
            return NULL;
        }
        k_wait_block(&p->waiters, p, K_WAIT_POOL, left);
        hal_critical_exit(crit);
        /* A free woke us; re-check, since a higher-priority task may have
         * taken the block before we ran. */
    }
}

void k_mempool_free(k_mempool *p, void *block)
{
    if (!owns(p, block)) {
        hal_panic("k_mempool_free: block not from this pool");
    }
    bool crit = hal_critical_enter();
    /* A double free would silently corrupt the free list elsewhere; here it
     * panics at the guilty call site. */
    for (void *f = p->free_list; f != NULL; f = *(void **)f) {
        if (f == block) {
            hal_critical_exit(crit);
            hal_panic("k_mempool_free: double free");
        }
    }
    *(void **)block = p->free_list;
    p->free_list = block;
    p->free_count++;
    k_wait_wake_one(&p->waiters);
    hal_critical_exit(crit);
}

size_t k_mempool_available(const k_mempool *p)
{
    return p->free_count;
}
