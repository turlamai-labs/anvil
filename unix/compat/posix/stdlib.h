/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * The heap (stdlib.h): malloc, free, calloc and realloc over sbrk.
 *
 * The heap is a list of free blocks in the memory sbrk gives the
 * program. Every block, free or in use, starts with a header of two
 * words: its size in bytes (the header included, a multiple of 8, so
 * that the byte after it is as aligned as the one before) and, while
 * it is free, the next free block. The list is not sorted: a freed
 * block goes to its head, so the block freed last is the one used
 * next. malloc takes the first block that fits and splits it when the
 * rest could hold a block of its own; the heap grows only when no free
 * block fits.
 *
 * What is not here: two free blocks next to each other stay two blocks
 * (nothing merges them, and the heap never shrinks), and a block is
 * never moved. Both are fine for programs that allocate what they
 * need and keep it, which is what the programs in Bellows do; a heap
 * that runs for long under allocation and free would want both.
 *
 * The free list is static and lives in this header, so a program made
 * of one source file (every program in Bellows is) has one list.
 */

#pragma once

#include <stddef.h>
#include <stdint.h>

#include <unistd.h>

#define HEAP_UNIT 8u
#define HEAP_MIN_BLOCK 16u   /* a header and one unit: the smallest block */

typedef struct heap_block {
    uint32_t size;              /* bytes, this header included, a multiple of HEAP_UNIT */
    struct heap_block *next;    /* the next free block; meaningless while in use */
} heap_block;

static heap_block *heap_free_list;

/* Asks sbrk for `size` bytes and puts them on the free list as one
 * block. False when no page is left. */
static inline bool heap_grow(uint32_t size)
{
    uint8_t *p = (uint8_t *)sbrk((intptr_t)size);
    if (p == (uint8_t *)-1) {
        return false;
    }
    heap_block *b = (heap_block *)p;
    b->size = size;
    b->next = heap_free_list;
    heap_free_list = b;
    return true;
}

static inline void *malloc(size_t n)
{
    if (n == 0u) {
        n = 1u;
    }
    uint32_t size = (uint32_t)((n + HEAP_UNIT - 1u) & ~(size_t)(HEAP_UNIT - 1u)) + (uint32_t)sizeof(heap_block);
    heap_block **prev = &heap_free_list;
    for (heap_block *b = heap_free_list; b != NULL; b = b->next) {
        if (b->size >= size) {
            if (b->size >= size + HEAP_MIN_BLOCK) {
                /* The block is split: the part after what was asked
                 * stays free. */
                heap_block *rest = (heap_block *)((uint8_t *)b + size);
                rest->size = b->size - size;
                rest->next = b->next;
                *prev = rest;
                b->size = size;
            } else {
                *prev = b->next;
            }
            return (void *)(b + 1);
        }
        prev = &b->next;
    }
    /* Nothing fits: the heap grows by what was asked, rounded up to a
     * page, and the search is made once more. */
    uint32_t grow = (size + 4095u) & ~4095u;
    if (!heap_grow(grow)) {
        return NULL;
    }
    return malloc(n);
}

static inline void free(void *p)
{
    if (p == NULL) {
        return;
    }
    heap_block *b = (heap_block *)p - 1;
    b->next = heap_free_list;
    heap_free_list = b;
}

static inline void *calloc(size_t count, size_t size)
{
    void *p = malloc(count * size);
    if (p != NULL) {
        uint8_t *bytes = (uint8_t *)p;
        for (size_t i = 0u; i < count * size; i++) {
            bytes[i] = 0u;
        }
    }
    return p;
}

static inline void *realloc(void *p, size_t n)
{
    if (p == NULL) {
        return malloc(n);
    }
    heap_block *old = (heap_block *)p - 1;
    size_t old_bytes = old->size - sizeof(heap_block);
    void *fresh = malloc(n);
    if (fresh == NULL) {
        return NULL;
    }
    size_t keep = old_bytes < n ? old_bytes : n;
    uint8_t *from = (uint8_t *)p;
    uint8_t *to = (uint8_t *)fresh;
    for (size_t i = 0u; i < keep; i++) {
        to[i] = from[i];
    }
    free(p);
    return fresh;
}
