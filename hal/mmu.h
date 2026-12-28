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
 * Granularity is one 1 MB section, which is what the short-descriptor
 * format of ARMv7-A offers at level 1. Finer mappings (4 KB pages) arrive
 * with per-process tables (M6); a program linked at a section boundary,
 * as the programs in examples/unix are, needs none, so the ELF loader of
 * M6 maps one section per segment.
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

/* Maps `size` bytes of normal memory at user address `va` to physical
 * address `pa` in `table`, readable, writable and executable in user mode.
 * `va` must be below 0x80000000 and 1 MB aligned. */
void hal_mmu_user_map(uint32_t *table, uintptr_t va, uintptr_t pa, size_t size);

/* Changes the access permission of `size` bytes already mapped in
 * `table`: writable false makes them read-only in user mode (the kernel
 * still writes), which is how copy-on-write marks a shared section.
 * Entries that map nothing are left alone. The caller flushes the TLB
 * (hal_mmu_tlb_flush) when `table` is the one the CPU uses. */
void hal_mmu_user_protect(uint32_t *table, uintptr_t va, size_t size, bool writable);

/* Entry `index` of the low half of `table` (0 to HAL_MMU_L1_ENTRIES / 2
 * - 1): the user address, the physical base and the write permission of
 * the section it maps; false when it maps nothing. This is what a fault
 * handler and fork walk a table with, instead of reading descriptors. */
bool hal_mmu_user_entry(const uint32_t *table, unsigned index, uintptr_t *va, uintptr_t *pa,
                        bool *writable);

/* Makes the CPU forget the translations it cached: needed after a change
 * to a table the CPU is using (hal_mmu_user_switch does it for a switch). */
void hal_mmu_tlb_flush(void);

/* Makes `table` the one the CPU uses for the low half: call before
 * entering user mode. The kernel keeps running on its own table through
 * TTBR1; nothing in the kernel changes address. */
void hal_mmu_user_switch(uint32_t *table);

/* Makes the kernel's table the one for the low half again (when no user
 * program is running). */
void hal_mmu_user_clear(void);
