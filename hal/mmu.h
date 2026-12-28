/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * Memory management unit interface. Only a CPU with an MMU has one, so only
 * the unix profile uses this header; the RTOS profile runs with addresses
 * as the chip wires them and needs none of it.
 *
 * Two address halves (ADR 0004). The kernel lives in the high half,
 * virtual addresses from 0x80000000 up, and the rule that turns a physical
 * address into the kernel's address for it is one bit: the kernel address
 * is the physical address with bit 31 set. A user program lives in the low
 * half, in a page table of its own that the kernel installs when it enters
 * user mode; from then on the kernel's table is reached through TTBR1
 * only, which is what keeps the kernel's mappings the same in every
 * process while the low half changes per process.
 *
 * The model for the kernel's table is the one every operating system
 * builds first: the board says what exists in physical memory and of which
 * kind, the HAL maps each region, and anything not listed does not exist
 * for the CPU. A wild pointer becomes a fault with an address in it.
 *
 * Two granularities. The kernel's table maps 1 MB sections, the shortest
 * descriptor (ARMv7-A short descriptors, level 1). A user table maps 4 KB
 * pages: each level-1 entry points at a level-2 table of 256 small pages,
 * so a program's memory is handed out a page at a time and a shared page
 * can be copied on the first write (k_proc.c). A level-2 table is 1 KB
 * and comes from a pool the HAL keeps (HAL_MMU_L2_TABLES of them).
 */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Size and alignment of a level-1 table (4096 entries of 1 MB). Allocate
 * one for a user program like this:
 *
 *   static uint32_t table[HAL_MMU_L1_ENTRIES] __attribute__((aligned(HAL_MMU_L1_ALIGN)));
 */
#define HAL_MMU_L1_ENTRIES 4096u
#define HAL_MMU_L1_ALIGN 16384u

/* Page size of a user table, entries per level-2 table (1 MB / 4 KB), and
 * how many level-2 tables the HAL has for all user tables together. A
 * table that maps 32 MB of pages uses 32 of them. */
#define HAL_MMU_PAGE 0x1000u
#define HAL_MMU_L2_ENTRIES 256u
#define HAL_MMU_L2_TABLES 32u
#define HAL_MMU_L2_ALIGN 1024u

/* Maps `size` bytes of normal memory starting at physical address `pa`
 * (RAM: cacheable, executable) in the kernel's table and returns the
 * kernel's address for it. Both arguments follow the 1 MB granularity:
 * `pa` must be aligned to 1 MB and `size` is rounded up. */
uintptr_t hal_mmu_map_ram(uintptr_t pa, size_t size);

/* Maps `size` bytes of device memory starting at `pa` in the kernel's
 * table and returns the kernel's address for it (peripherals: never
 * cached, never executed from, reads and writes kept in order). Same
 * alignment rules as hal_mmu_map_ram(). */
uintptr_t hal_mmu_map_dev(uintptr_t pa, size_t size);

/* True while the MMU translates (the boot code turns it on; nothing turns
 * it off). */
bool hal_mmu_on(void);

/* Number of 1 MB sections the kernel's table maps. */
unsigned hal_mmu_sections(void);

/* User program tables ------------------------------------------------------ */

/* Maps `size` bytes at user address `va` to physical address `pa` in
 * `table`, readable, writable and executable in user mode. Both
 * addresses must be page aligned (HAL_MMU_PAGE); `va` below 0x80000000.
 * A level-2 table is taken from the pool for each megabyte touched. */
void hal_mmu_user_map(uint32_t *table, uintptr_t va, uintptr_t pa, size_t size);

/* Changes the access permission of `size` bytes already mapped in
 * `table`: writable false makes them read-only in user mode (the kernel
 * still writes), which is how copy-on-write marks a shared page.
 * Entries that map nothing are left alone. The caller flushes the TLB
 * (hal_mmu_tlb_flush) when `table` is the one the CPU uses. */
void hal_mmu_user_protect(uint32_t *table, uintptr_t va, size_t size, bool writable);

/* The page mapped at `va` (any address in it): its physical address and
 * write permission; false when nothing is mapped there. This is what a
 * fault handler walks a table with, instead of reading descriptors. */
bool hal_mmu_user_page(const uint32_t *table, uintptr_t va, uintptr_t *pa, bool *writable);

/* The next page mapped at or after *va: sets *va to it (page aligned) and
 * gives its physical address and write permission; false when none is left
 * below 0x80000000. Call again with the *va it set to walk the table:
 *
 *   uintptr_t va = 0, pa; bool w;
 *   while (hal_mmu_user_next_page(t, &va, &pa, &w)) { ... va += HAL_MMU_PAGE; }
 */
bool hal_mmu_user_next_page(const uint32_t *table, uintptr_t *va, uintptr_t *pa, bool *writable);

/* Makes the CPU forget the translations it cached: needed after a change
 * to a table the CPU is using (hal_mmu_user_switch does it for a switch). */
void hal_mmu_tlb_flush(void);

/* Empties the low half of `table` and gives its level-2 tables back to the
 * pool. Call when the process that owns it is gone (after its pages are
 * released); never on the table the CPU uses. */
void hal_mmu_user_table_clear(uint32_t *table);

/* Maps nothing at `size` bytes from `va` any more (page aligned); the
 * pages stay allocated, the caller releases them (k_page.h). The caller
 * flushes the TLB when `table` is the one the CPU uses. */
void hal_mmu_user_unmap(uint32_t *table, uintptr_t va, size_t size);

/* Makes `table` the one the CPU uses for the low half: call before
 * entering user mode. The kernel keeps running on its own table through
 * TTBR1; nothing in the kernel changes address. */
void hal_mmu_user_switch(uint32_t *table);

/* Makes the kernel's table the one for the low half again (when no user
 * program is running). */
void hal_mmu_user_clear(void);
