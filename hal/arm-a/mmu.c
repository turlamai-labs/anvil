/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * ARMv7-A MMU: one level-1 table in the short-descriptor format, mapped at
 * identity, enabled with caches. See hal/mmu.h for the contract.
 *
 * The short-descriptor format walks one table for a 1 MB section: the top
 * 12 bits of the virtual address index the table, and the entry holds the
 * physical section number plus its attributes. No second level is needed
 * for the kernel, and the walk is a single read.
 */

#include <inttypes.h>

#include <hal/arm-a/arm-a.h>
#include <hal/hal.h>
#include <hal/mmu.h>

/* Short-descriptor section entry (ARMv7-A B3.5.1). Bits [1:0] name the
 * entry: 00 fault, 01 a pointer to a second-level table, 10 or 11 a 1 MB
 * section. Writing 01 by mistake makes the walker read a second-level
 * table out of the section's own memory, and every access gets a page
 * translation fault; the fault status is the quickest way to notice. */
#define L1_SECTION (2u << 0)
#define L1_XN (1u << 4)       /* execute never */
#define L1_DOMAIN0 (0u << 5)  /* bits [8:5]: domain 0 */
#define L1_AP_FULL (3u << 10) /* bits [11:10]: read/write, any privilege */
#define L1_TEX(TEX) ((TEX) << 12)
#define L1_SHAREABLE (1u << 16)
#define L1_B (1u << 2)
#define L1_C (1u << 3)

/* Normal memory, write-back, write-allocate: TEX=0 C=1 B=1. */
#define RAM_ATTRS (L1_C | L1_B)
/* Shareable device: TEX=0 C=0 B=0, with the shareable bit set and no
 * execution. Device memory is never cached and the processor keeps the
 * order of accesses to it, which is what a peripheral register needs. */
#define DEV_ATTRS (L1_SHAREABLE | L1_XN)

#define SECTION_SIZE 0x100000u
#define L1_ENTRIES 4096u

/* The table must be 16 KB aligned: TTBR0 keeps bits [31:14]. */
__attribute__((aligned(16384))) static uint32_t s_l1[L1_ENTRIES];

static bool s_on;
static unsigned s_sections;

/* Writes one entry; `pa` must be a section base. */
static void set_entry(uintptr_t pa, uint32_t attrs)
{
    s_l1[pa >> 20] = ((uint32_t)pa & 0xFFF00000u) | L1_SECTION | L1_DOMAIN0 | L1_AP_FULL | attrs;
}

static void map_range(uintptr_t pa, size_t size, uint32_t attrs)
{
    if ((pa & (SECTION_SIZE - 1u)) != 0u) {
        hal_panic("mmu: %#" PRIxPTR " is not 1 MB aligned", pa);
    }
    uintptr_t end = pa + ((size + SECTION_SIZE - 1u) & ~(size_t)(SECTION_SIZE - 1u));
    for (uintptr_t a = pa; a < end; a += SECTION_SIZE) {
        set_entry(a, attrs);
        s_sections++;
    }
}

void hal_mmu_map_ram(uintptr_t pa, size_t size)
{
    map_range(pa, size, RAM_ATTRS);
}

void hal_mmu_map_dev(uintptr_t pa, size_t size)
{
    map_range(pa, size, DEV_ATTRS);
}

void hal_mmu_enable(void)
{
    if (s_on) {
        return;
    }
    /* Nothing in the caches can reference stale data: they were off until
     * now, so the instruction cache and the TLB are all that is stale. */
    arm_a_icache_invalidate();
    arm_a_tlb_flush();
    arm_a_branch_flush();
    arm_a_dsb();

    /* Walk attributes in TTBR0: inner and outer write-back, shareable. */
    arm_a_ttbr0_set((uint32_t)s_l1 | 0x129u);
    arm_a_ttbcr_set(0u);           /* all 4 GB through TTBR0 */
    arm_a_dacr_set(0x55555555u);   /* client of every domain */
    arm_a_tlb_flush();
    arm_a_dsb();

    uint32_t sctlr = arm_a_sctlr();
    sctlr |= SCTLR_MMU | SCTLR_DCACHE | SCTLR_ICACHE;
    arm_a_sctlr_set(sctlr); /* isb inside: the next fetch goes through the MMU */
    s_on = true;
}

bool hal_mmu_on(void)
{
    return s_on;
}

unsigned hal_mmu_sections(void)
{
    return s_sections;
}
