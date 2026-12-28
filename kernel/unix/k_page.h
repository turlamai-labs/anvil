/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * Pages. The physical memory the unix profile gives to programs is one
 * arena, 32 MB from K_PAGE_ARENA_PA, handed out in 4 KB pages: the unit
 * the MMU maps through a second-level table (hal/mmu.h). One bit per
 * page says allocated (8192 bits, 1 KB); one byte per page counts the
 * page tables that map it, which is what copy-on-write needs (k_proc.c):
 * a page two processes share is freed when the last table lets it go.
 *
 * There is no order, no buddy, no slab: a bitmap and a count. The kernel
 * itself does not allocate from here; it is the programs' memory.
 */

#pragma once

#include <stdbool.h>
#include <stdint.h>

#define K_PAGE 0x1000u
#define K_PAGE_ARENA_PA 0x41000000u
#define K_PAGE_ARENA_END 0x43000000u
#define K_PAGE_COUNT ((K_PAGE_ARENA_END - K_PAGE_ARENA_PA) / K_PAGE)

/* A free page of the arena, zeroed; panics when the arena is full. */
uint32_t k_page_alloc(void);

/* One more page table maps the page (fork, copy on write). */
void k_page_share(uint32_t pa);

/* How many tables map the page; 0 for a free page. */
uint32_t k_page_refs(uint32_t pa);

/* One table stops mapping the page. True when that was the last one and
 * the page is free again; false while another table still maps it. */
bool k_page_release(uint32_t pa);

/* True for an address inside the arena. */
bool k_page_in_arena(uint32_t pa);

/* The kernel's own address for a physical page (ADR 0004: bit 31). */
void *k_page_kernel_va(uint32_t pa);
