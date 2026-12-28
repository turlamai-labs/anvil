/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * Pages (see k_page.h). Read it in this order: the bitmap and the count,
 * then the four calls.
 */

#include <hal/hal.h>

#include <kernel/unix/k_page.h>
#include <lib/string.h>

/* Bit i set: page i allocated. 8192 pages in 256 words. */
static uint32_t s_bits[K_PAGE_COUNT / 32u];
/* Table mappings per page; a page is free when both are zero. */
static uint8_t s_refs[K_PAGE_COUNT];

bool k_page_in_arena(uint32_t pa)
{
    return pa >= K_PAGE_ARENA_PA && pa < K_PAGE_ARENA_END;
}

static uint32_t index_of(uint32_t pa)
{
    return (pa - K_PAGE_ARENA_PA) / K_PAGE;
}

uint32_t k_page_alloc(void)
{
    for (uint32_t w = 0; w < K_PAGE_COUNT / 32u; w++) {
        if (s_bits[w] == 0xFFFFFFFFu) {
            continue;
        }
        for (uint32_t b = 0; b < 32u; b++) {
            uint32_t mask = 1u << b;
            if (s_bits[w] & mask) {
                continue;
            }
            s_bits[w] |= mask;
            uint32_t i = w * 32u + b;
            s_refs[i] = 1u;
            uint32_t pa = K_PAGE_ARENA_PA + i * K_PAGE;
            memset(k_page_kernel_va(pa), 0, K_PAGE);
            return pa;
        }
    }
    hal_panic("k_page: arena full");
}

void k_page_share(uint32_t pa)
{
    if (k_page_in_arena(pa) && s_refs[index_of(pa)] != 0u) {
        s_refs[index_of(pa)]++;
    }
}

uint32_t k_page_refs(uint32_t pa)
{
    if (!k_page_in_arena(pa)) {
        return 0u;
    }
    return s_refs[index_of(pa)];
}

bool k_page_release(uint32_t pa)
{
    if (!k_page_in_arena(pa)) {
        return false;
    }
    uint32_t i = index_of(pa);
    if (s_refs[i] == 0u) {
        return false;
    }
    s_refs[i]--;
    if (s_refs[i] != 0u) {
        return false;
    }
    s_bits[i / 32u] &= ~(1u << (i % 32u));
    return true;
}

void *k_page_kernel_va(uint32_t pa)
{
    return (void *)(uintptr_t)(pa | 0x80000000u);
}
