/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * Memory management unit interface. Only a CPU with an MMU has one, so only
 * the unix profile uses this header; the RTOS profile runs with addresses
 * as the chip wires them and needs none of it.
 *
 * The model is the one every operating system builds first: the board says
 * what exists in physical memory and of which kind, the HAL writes one page
 * table that maps every byte of it at its own address (an identity map), and
 * then turns the MMU on. Everything that is not on the board's list is not
 * mapped, and a wild pointer becomes a fault with an address instead of a
 * silent write into some peripheral.
 *
 * Granularity here is one 1 MB section, which is what the short-descriptor
 * format of ARMv7-A offers at level 1. Finer mappings (4 KB pages) arrive
 * with user processes, which need them; the kernel itself fits in sections.
 */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Maps `size` bytes of normal memory starting at physical address `pa`
 * (RAM: cacheable, executable). Both addresses must be 1 MB aligned; the
 * size is rounded up to 1 MB. Call before hal_mmu_enable(). */
void hal_mmu_map_ram(uintptr_t pa, size_t size);

/* Maps `size` bytes of device memory starting at `pa` (peripherals:
 * never cached, never executed from, reads and writes kept in order).
 * Same alignment rules as hal_mmu_map_ram(). */
void hal_mmu_map_dev(uintptr_t pa, size_t size);

/* Installs the table built by the two calls above, flushes the TLB and
 * enables the MMU with both caches on. Idempotent. Interrupts must be
 * masked while this runs, which the boot path guarantees. */
void hal_mmu_enable(void);

/* True once the MMU translates addresses. */
bool hal_mmu_on(void);

/* Number of 1 MB sections in the table that map something. */
unsigned hal_mmu_sections(void);
