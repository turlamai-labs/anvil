/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * Lesson 6: a memory pool.
 *
 * pool (priority 4) takes all four blocks, then blocks on a fifth
 * allocation for up to 400 ticks. pool-helper (priority 6) frees one block
 * at tick 1500; the free wakes pool, which then returns everything.
 *
 * Lines the smoke test asserts:
 *   [pool  ] allocated 4, free=0
 *   [pool  ] got block after wait, free=0
 *   [pool  ] freed 4, free=4
 */

#include <inttypes.h>

#include <hal/hal.h>
#include <rtos/kernel/k_pool.h>
#include <rtos/kernel/k_task.h>

#include <rtos/examples/demos.h>

#define POOL_BLOCKS 4
#define POOL_BLOCK_BYTES 32

static uint32_t s_stack_pool[DEMO_STACK_WORDS];
static uint32_t s_stack_pool_helper[DEMO_STACK_WORDS];

static k_mempool s_pool;
/* Declared as words so alignment is guaranteed; the pool uses the bytes. */
static uint32_t s_pool_storage[POOL_BLOCKS * POOL_BLOCK_BYTES / sizeof(uint32_t)];
static void *s_blocks[POOL_BLOCKS];

static void pool_task(void *arg)
{
    (void)arg;
    k_sleep(1300);
    for (size_t i = 0; i < POOL_BLOCKS; i++) {
        s_blocks[i] = k_mempool_alloc(&s_pool, 0);
    }
    k_printf("[pool  ] allocated %u, free=%u\n", (unsigned)POOL_BLOCKS,
             (unsigned)k_mempool_available(&s_pool));
    /* The helper frees index 2 while we wait here. */
    void *extra = k_mempool_alloc(&s_pool, 400);
    k_printf("[pool  ] got block after wait, free=%u\n", (unsigned)k_mempool_available(&s_pool));
    for (size_t i = 0; i < POOL_BLOCKS; i++) {
        if (i != 2) {
            k_mempool_free(&s_pool, s_blocks[i]);
        }
    }
    k_mempool_free(&s_pool, extra);
    k_printf("[pool  ] freed %u, free=%u\n", (unsigned)POOL_BLOCKS,
             (unsigned)k_mempool_available(&s_pool));
}

static void pool_helper_task(void *arg)
{
    (void)arg;
    k_sleep(1500);
    k_mempool_free(&s_pool, s_blocks[2]);
}

void demo_pool(void)
{
    k_mempool_init(&s_pool, s_pool_storage, POOL_BLOCK_BYTES, POOL_BLOCKS);
    k_task_create("pool", 4, pool_task, NULL, s_stack_pool, DEMO_STACK_WORDS);
    k_task_create("pool-helper", 6, pool_helper_task, NULL, s_stack_pool_helper, DEMO_STACK_WORDS);
}
