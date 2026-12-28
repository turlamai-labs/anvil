/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * ARMv7-A MMU: level-1 tables in the short-descriptor format, sections of
 * 1 MB, translation on since boot. See hal/mmu.h for the contract and
 * hal/arm-a/startup.S for the bootstrap that builds the first entries.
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
#define L1_AP_PRIV (1u << 10) /* bits [11:10]: privileged read/write only */
#define L1_AP_FULL (3u << 10) /* bits [11:10]: read/write, any privilege */
#define L1_APX (1u << 15)     /* with AP full: user read-only, privileged write */
#define L1_SHAREABLE (1u << 16)
#define L1_B (1u << 2)
#define L1_C (1u << 3)

/* Normal memory, write-back, write-allocate: TEX=0 C=1 B=1. */
#define RAM_ATTRS (L1_C | L1_B)
/* Shareable device: TEX=0 C=0 B=0, with the shareable bit set and no
 * execution. Device memory is never cached and the processor keeps the
 * order of accesses to it, which is what a peripheral register needs. */
#define DEV_ATTRS (L1_SHAREABLE | L1_XN)

/* The kernel's address for a physical address: bit 31 set. Same rule as
 * KVA_OFFSET in the linker scripts and startup.S. */
#define KVA_OFFSET 0x80000000u

#define SECTION_SIZE 0x100000u

/* The kernel's table. startup.S fills its first entries before C runs
 * (at the physical address, with the top bit cleared); this file owns it
 * from then on. TTBR0 and TTBR1 both point at it until a user program
 * takes TTBR0. Must be 16 KB aligned: TTBR1 keeps bits [31:7] and TTBR0
 * (with TTBCR.N = 1) bits [31:6] as the base. */
__attribute__((aligned(HAL_MMU_L1_ALIGN))) uint32_t hal_arm_a_l1_table[HAL_MMU_L1_ENTRIES];

static unsigned s_sections;

/* Walk attributes in the base registers, left at zero: non-cacheable,
 * non-shareable. The attribute bits sit at different positions in TTBR0
 * (with TTBCR.N = 1) and TTBR1, so the one value that means the same in
 * both is zero; the table is small and read through the TLB. */
#define TTBR_ATTRS 0u

/* Writes one entry; `pa` must be a section base. The entry the walker
 * reads for a kernel address is bits [31:20] of the address (TTBR1), so
 * 0xc0081000 lives in entry 0xc00. The same table is also the one the
 * bootstrap ran on, where the index is bits [30:20] (TTBR0 with
 * TTBCR.N = 1): the physical address 0x40081000 lives in entry 0x400,
 * the user program's window. */
static void set_entry(uint32_t *table, uintptr_t idx, uintptr_t pa, uint32_t attrs)
{
    table[idx] = ((uint32_t)pa & 0xFFF00000u) | L1_SECTION | L1_DOMAIN0 | attrs;
}

/* Kernel table: index of the entry for a kernel address. */
static uintptr_t kidx(uintptr_t va)
{
    return va >> 20;
}

static void map_range(uint32_t *table, uintptr_t va, uintptr_t pa, size_t size, uint32_t attrs)
{
    if ((pa & (SECTION_SIZE - 1u)) != 0u) {
        hal_panic("mmu: %#" PRIxPTR " is not 1 MB aligned", pa);
    }
    uintptr_t end = pa + ((size + SECTION_SIZE - 1u) & ~(size_t)(SECTION_SIZE - 1u));
    for (uintptr_t a = pa, v = va; a < end; a += SECTION_SIZE, v += SECTION_SIZE) {
        set_entry(table, kidx(v), a, attrs);
        s_sections++;
    }
}

static uintptr_t kva(uintptr_t pa)
{
    return pa | KVA_OFFSET;
}

uintptr_t hal_mmu_map_ram(uintptr_t pa, size_t size)
{
    map_range(hal_arm_a_l1_table, kva(pa), pa, size, RAM_ATTRS | L1_AP_PRIV);
    return kva(pa);
}

uintptr_t hal_mmu_map_dev(uintptr_t pa, size_t size)
{
    map_range(hal_arm_a_l1_table, kva(pa), pa, size, DEV_ATTRS | L1_AP_PRIV);
    return kva(pa);
}

bool hal_mmu_on(void)
{
    return (arm_a_sctlr() & SCTLR_MMU) != 0u;
}

unsigned hal_mmu_sections(void)
{
    return s_sections;
}

/* User program tables ---------------------------------------------------- */

void hal_mmu_user_map(uint32_t *table, uintptr_t va, uintptr_t pa, size_t size)
{
    if (va >= KVA_OFFSET || (va >> 20) >= HAL_MMU_L1_ENTRIES) {
        hal_panic("mmu: user address %#" PRIxPTR " is not in the low half", va);
    }
    uintptr_t end = pa + ((size + SECTION_SIZE - 1u) & ~(size_t)(SECTION_SIZE - 1u));
    for (uintptr_t a = pa, v = va; a < end; a += SECTION_SIZE, v += SECTION_SIZE) {
        set_entry(table, v >> 20, a, RAM_ATTRS | L1_AP_FULL);
    }
}

void hal_mmu_user_protect(uint32_t *table, uintptr_t va, size_t size, bool writable)
{
    if (va >= KVA_OFFSET) {
        hal_panic("mmu: user address %#" PRIxPTR " is not in the low half", va);
    }
    uintptr_t end = va + ((size + SECTION_SIZE - 1u) & ~(size_t)(SECTION_SIZE - 1u));
    for (uintptr_t v = va; v < end; v += SECTION_SIZE) {
        uint32_t *e = &table[v >> 20];
        if ((*e & 0x3u) != L1_SECTION) {
            continue;   /* maps nothing: not ours to change */
        }
        /* AP = full with APX set is user read-only, privileged write. */
        *e = (*e & ~((3u << 10) | L1_APX)) | L1_AP_FULL | (writable ? 0u : L1_APX);
    }
}

bool hal_mmu_user_entry(const uint32_t *table, unsigned index, uintptr_t *va, uintptr_t *pa,
                        bool *writable)
{
    if (index >= HAL_MMU_L1_ENTRIES / 2u) {
        return false;
    }
    uint32_t d = table[index];
    if ((d & 0x3u) != L1_SECTION) {
        return false;
    }
    *va = (uintptr_t)index << 20;
    *pa = d & 0xFFF00000u;
    *writable = (d & L1_APX) == 0u && (d & (3u << 10)) == L1_AP_FULL;
    return true;
}

void hal_mmu_tlb_flush(void)
{
    arm_a_tlb_flush();
}

/* The base registers hold physical addresses; tables live in RAM, so the
 * kernel's address of a table has the top bit set and must lose it. */
static uint32_t ttbr_base(const uint32_t *table)
{
    return ((uint32_t)table & ~KVA_OFFSET) | TTBR_ATTRS;
}

void hal_mmu_user_switch(uint32_t *table)
{
    arm_a_ttbr0_set(ttbr_base(table));
    arm_a_tlb_flush();
}

void hal_mmu_user_clear(void)
{
    arm_a_ttbr0_set(ttbr_base(hal_arm_a_l1_table));
    arm_a_tlb_flush();
}
