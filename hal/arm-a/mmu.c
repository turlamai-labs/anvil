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

/* User program tables ----------------------------------------------------
 *
 * Second-level tables (ARMv7-A B3.5.1, short descriptors). A level-1
 * entry either maps a 1 MB section on its own (the kernel's table) or
 * points at a level-2 table of 256 small pages of 4 KB; the walker then
 * takes bits [19:12] of the address as the index into that table. A user
 * table uses the second kind for everything it maps, so a program's
 * memory is handed out in pages and copy-on-write copies a page.
 *
 * A level-2 table is 1 KB and must be 1 KB aligned. They come from a
 * fixed pool in this file (HAL_MMU_L2_TABLES of them): a table belongs
 * to the level-1 table that points at it, and goes back to the pool
 * when that table is cleared (hal_mmu_user_table_clear). The pool is
 * the HAL's because a level-2 table is an MMU resource, like the level-1
 * table itself; the kernel's page allocator (k_page.h) hands out the
 * pages the entries point at.
 */

/* Level-1 entry that points at a level-2 table: bits [1:0] = 01. */
#define L1_PAGE_TABLE (1u << 0)
/* Small page entry (level 2): bits [1:0] = 10 (11 would be execute
 * never), B bit 2, C bit 3, AP [5:4], TEX [8:6], APX bit 9, base
 * [31:12]. There is no domain: the level-1 entry's applies. */
#define L2_SMALL (2u << 0)
#define L2_B (1u << 2)
#define L2_C (1u << 3)
#define L2_AP_FULL (3u << 4)
#define L2_APX (1u << 9)   /* with AP full: user read-only, privileged write */
#define L2_BASE 0xFFFFF000u

__attribute__((aligned(HAL_MMU_L2_ALIGN))) static uint32_t s_l2[HAL_MMU_L2_TABLES][HAL_MMU_L2_ENTRIES];
static uint32_t s_l2_used;   /* bit i: s_l2[i] belongs to some table */

/* The pool entry a level-1 entry points at; -1 when none does. */
static int l2_index(uint32_t l1e)
{
    uint32_t pa = l1e & ~0x3u;
    for (uint32_t i = 0; i < HAL_MMU_L2_TABLES; i++) {
        if (((uint32_t)(uintptr_t)s_l2[i] & ~KVA_OFFSET) == pa) {
            return (int)i;
        }
    }
    return -1;
}

/* The level-2 table for the megabyte holding `va`, made if the entry
 * maps nothing yet; -1 when the entry is a section, not ours. The entry
 * holds the table's physical address (the walker reads it), so the
 * pool entry is found again by that address. */
static int l2_for(uint32_t *table, uintptr_t va)
{
    uint32_t *e = &table[va >> 20];
    if ((*e & 0x3u) == L1_PAGE_TABLE) {
        return l2_index(*e);
    }
    if (*e != 0u) {
        return -1;
    }
    for (uint32_t i = 0; i < HAL_MMU_L2_TABLES; i++) {
        if ((s_l2_used & (1u << i)) == 0u) {
            s_l2_used |= 1u << i;
            memset(s_l2[i], 0, sizeof(s_l2[i]));
            *e = (((uint32_t)(uintptr_t)s_l2[i] & ~KVA_OFFSET) & ~0x3u) | L1_PAGE_TABLE | L1_DOMAIN0;
            return (int)i;
        }
    }
    hal_panic("mmu: out of level-2 tables");
}

static void l2_free_all(uint32_t *table)
{
    for (uint32_t i = 0; i < HAL_MMU_L1_ENTRIES / 2u; i++) {
        if ((table[i] & 0x3u) == L1_PAGE_TABLE) {
            int j = l2_index(table[i]);
            if (j >= 0) {
                s_l2_used &= ~(1u << j);
            }
        }
        table[i] = 0u;
    }
}

static void check_user_va(uintptr_t va)
{
    if (va >= KVA_OFFSET) {
        hal_panic("mmu: user address %#" PRIxPTR " is not in the low half", va);
    }
}

/* Writes the small-page entry: bits [1:0], B, C, AP full, and the base. */
static uint32_t small_entry(uintptr_t pa)
{
    return ((uint32_t)pa & L2_BASE) | L2_SMALL | L2_B | L2_C | L2_AP_FULL;
}

void hal_mmu_user_map(uint32_t *table, uintptr_t va, uintptr_t pa, size_t size)
{
    check_user_va(va);
    if ((va & (HAL_MMU_PAGE - 1u)) != 0u || (pa & (HAL_MMU_PAGE - 1u)) != 0u) {
        hal_panic("mmu: %#" PRIxPTR " -> %#" PRIxPTR " is not page aligned", va, pa);
    }
    for (uintptr_t off = 0; off < size; off += HAL_MMU_PAGE) {
        int i = l2_for(table, va + off);
        if (i < 0) {
            hal_panic("mmu: %#" PRIxPTR " is mapped as a section", va + off);
        }
        s_l2[i][((va + off) >> 12) & 0xFFu] = small_entry(pa + off);
    }
}

void hal_mmu_user_protect(uint32_t *table, uintptr_t va, size_t size, bool writable)
{
    check_user_va(va);
    for (uintptr_t off = 0; off < size; off += HAL_MMU_PAGE) {
        int i = l2_index(table[(va + off) >> 20]);
        if (i < 0) {
            continue;   /* maps nothing: not ours to change */
        }
        uint32_t *e = &s_l2[i][((va + off) >> 12) & 0xFFu];
        if ((*e & 0x3u) != L2_SMALL) {
            continue;
        }
        /* AP = full with APX set is user read-only, privileged write. */
        *e = (*e & ~(L2_AP_FULL | L2_APX)) | L2_AP_FULL | (writable ? 0u : L2_APX);
    }
}

bool hal_mmu_user_page(const uint32_t *table, uintptr_t va, uintptr_t *pa, bool *writable)
{
    if (va >= KVA_OFFSET) {
        return false;
    }
    int i = l2_index(table[va >> 20]);
    if (i < 0) {
        return false;
    }
    uint32_t d = s_l2[i][(va >> 12) & 0xFFu];
    if ((d & 0x3u) != L2_SMALL) {
        return false;
    }
    *pa = d & L2_BASE;
    *writable = (d & L2_APX) == 0u;
    return true;
}

/* Walks the table a megabyte and a level-2 entry at a time, not a page
 * at a time: 2048 entries of 256 pages, with the empty ones skipped. */
bool hal_mmu_user_next_page(const uint32_t *table, uintptr_t *va, uintptr_t *pa, bool *writable)
{
    uintptr_t v = *va & ~(HAL_MMU_PAGE - 1u);
    for (uint32_t l1 = (uint32_t)(v >> 20); l1 < HAL_MMU_L1_ENTRIES / 2u; l1++) {
        int i = l2_index(table[l1]);
        if (i < 0) {
            v = ((uintptr_t)l1 + 1u) << 20;
            continue;
        }
        for (uint32_t l2 = (l1 == (v >> 20)) ? ((v >> 12) & 0xFFu) : 0u; l2 < HAL_MMU_L2_ENTRIES;
             l2++) {
            uint32_t d = s_l2[i][l2];
            if ((d & 0x3u) != L2_SMALL) {
                continue;
            }
            *va = ((uintptr_t)l1 << 20) | ((uintptr_t)l2 << 12);
            *pa = d & L2_BASE;
            *writable = (d & L2_APX) == 0u;
            return true;
        }
        v = ((uintptr_t)l1 + 1u) << 20;
    }
    return false;
}

/* Empties the table's low half and gives its level-2 tables back. */
void hal_mmu_user_table_clear(uint32_t *table)
{
    l2_free_all(table);
}

void hal_mmu_user_unmap(uint32_t *table, uintptr_t va, size_t size)
{
    check_user_va(va);
    for (uintptr_t off = 0; off < size; off += HAL_MMU_PAGE) {
        int i = l2_index(table[(va + off) >> 20]);
        if (i >= 0) {
            s_l2[i][((va + off) >> 12) & 0xFFu] = 0u;
        }
    }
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
