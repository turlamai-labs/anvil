/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * Processes (see k_proc.h). Read it in this order: the arena, the
 * loader's callback, spawn, the run loop, then fork.
 */

#include <inttypes.h>

#include <kernel/unix/k_proc.h>

#include <hal/hal.h>
#include <kernel/unix/k_elf.h>
#include <kernel/unix/k_file.h>
#include <kernel/unix/k_vfs.h>
#include <lib/string.h>

typedef enum {
    K_PROC_FREE,
    K_PROC_RUNNING,
    K_PROC_ZOMBIE,
} k_proc_state;

struct k_proc {
    const char *name;
    k_proc_state state;
    k_pid parent;
    uint32_t arg;
    uint32_t exit_code;
    bool faulted;
    /* Where the program resumes: written at spawn and exec for a program
     * that never ran, saved at fork, loaded when it is run again. */
    hal_user_ctx ctx;
    uint32_t table[HAL_MMU_L1_ENTRIES] __attribute__((aligned(HAL_MMU_L1_ALIGN)));
};

static struct k_proc s_procs[K_MAX_PROCS];
static k_pid s_current = K_PID_NONE;
/* One bit per section of the arena, set while allocated. 32 MB of 1 MB
 * sections is exactly one word, which is all the allocator is. */
static uint32_t s_arena_bits;

/* The arena ---------------------------------------------------------------- */

uint32_t k_proc_section_alloc(void)
{
    for (uint32_t i = 0; i < 32u; i++) {
        if ((s_arena_bits & (1u << i)) == 0u) {
            s_arena_bits |= 1u << i;
            return K_PROC_ARENA_PA + i * K_PROC_SECTION;
        }
    }
    hal_panic("k_proc: arena full");
}

void k_proc_section_free(uint32_t pa)
{
    if (pa < K_PROC_ARENA_PA || pa >= K_PROC_ARENA_END) {
        return;
    }
    s_arena_bits &= ~(1u << ((pa - K_PROC_ARENA_PA) / K_PROC_SECTION));
}

/* Gives back every section the table maps, then empties the table: what
 * happens to an address space when its process exits or execs. */
static void table_release(uint32_t *table)
{
    for (uint32_t i = 0; i < HAL_MMU_L1_ENTRIES / 2u; i++) {
        if (table[i] != 0u) {
            k_proc_section_free(table[i] & 0xFFF00000u);
            table[i] = 0u;
        }
    }
}

/* The kernel's own address for a physical address (ADR 0004: bit 31). */
static void *kernel_va(uint32_t pa)
{
    return (void *)(uintptr_t)(pa | 0x80000000u);
}

/* Maps the sections a segment covers, copies the file bytes into them and
 * zeroes the rest (the program's .bss). `ctx` is the process's table. */
static bool load_segment(void *ctx, uint32_t va, const uint8_t *src, uint32_t filesz,
                         uint32_t memsz)
{
    uint32_t *table = ctx;
    if (va >= 0x80000000u || memsz == 0u) {
        k_printf("k_proc: segment at %#" PRIx32 " is not a user segment\n", va);
        return false;
    }
    uint32_t first = va & ~(K_PROC_SECTION - 1u);
    uint32_t last = (va + memsz - 1u) & ~(K_PROC_SECTION - 1u);
    for (uint32_t sec = first; sec <= last; sec += K_PROC_SECTION) {
        uint32_t pa = k_proc_section_alloc();
        hal_mmu_user_map(table, sec, pa, K_PROC_SECTION);
        uint32_t start = sec < va ? va : sec;
        uint32_t end = va + memsz;
        if (end > sec + K_PROC_SECTION) {
            end = sec + K_PROC_SECTION;
        }
        uint8_t *dst = (uint8_t *)kernel_va(pa + (start - sec));
        uint32_t n = end - start;
        uint32_t in_file = (va + filesz > start) ? (va + filesz - start) : 0u;
        if (in_file > n) {
            in_file = n;
        }
        memcpy(dst, src + (start - va), in_file);
        memset(dst + in_file, 0, n - in_file);
    }
    return true;
}

/* spawn -------------------------------------------------------------------- */

/* Loads the ELF the vnode holds into the process's fresh table, with the
 * stack section mapped first; the entry is in *entry. */
static bool proc_load(struct k_proc *p, const k_vnode *file, uint32_t *entry)
{
    memset(p->table, 0, sizeof(p->table));
    hal_mmu_user_map(p->table, K_PROC_STACK_VA, k_proc_section_alloc(), K_PROC_SECTION);
    k_elf_info info;
    if (!k_elf_load(file->data, file->size, load_segment, p->table, &info)) {
        table_release(p->table);
        return false;
    }
    *entry = info.entry;
    return true;
}

/* The registers a program starts with: r0 = arg, sp at the top of the
 * stack section, lr 0 (a return from user_main is a fault), user mode
 * with interrupts enabled, Thumb if the entry says so. */
static void ctx_start(hal_user_ctx *ctx, uint32_t entry, uint32_t arg)
{
    memset(ctx, 0, sizeof(*ctx));
    ctx->r0 = arg;
    ctx->sp_usr = K_PROC_STACK_VA + K_PROC_SECTION;
    ctx->pc = entry & ~1u;
    ctx->cpsr = 0x10u | ((entry & 1u) ? 0x20u : 0u);
}

static struct k_proc *proc_slot(k_pid pid)
{
    return (pid > 0u && pid < K_MAX_PROCS) ? &s_procs[pid] : NULL;
}

k_pid k_proc_spawn(const char *path, uint32_t arg)
{
    k_vnode file;
    if (!k_vfs_lookup(path, &file) || file.kind != K_VNODE_FILE) {
        k_printf("k_proc: %s is not a file\n", path);
        return K_PID_NONE;
    }
    k_pid pid = K_PID_NONE;
    for (k_pid i = 1; i < K_MAX_PROCS; i++) {
        if (s_procs[i].state == K_PROC_FREE) {
            pid = i;
            break;
        }
    }
    if (pid == K_PID_NONE) {
        k_printf("k_proc: table full, %s not started\n", path);
        return K_PID_NONE;
    }
    struct k_proc *p = &s_procs[pid];
    uint32_t entry = 0u;
    if (!proc_load(p, &file, &entry)) {
        return K_PID_NONE;
    }
    p->name = file.name;
    p->state = K_PROC_RUNNING;
    p->parent = K_PID_NONE;
    p->arg = arg;
    ctx_start(&p->ctx, entry, arg);
    k_printf("[unix  ] proc %" PRIu32 " (%s): %s, %" PRIu32 " bytes, entry %#" PRIx32 "\n",
             (uint32_t)pid, p->name, path, file.size, entry);
    return pid;
}

/* The run loop -------------------------------------------------------------
 *
 * A process runs from its saved context: the one ctx_start wrote for a
 * process that never ran, or the one fork saved. hal_user_enter_ctx
 * returns when the process that was running exits (or faults). Which
 * one that is, is s_current: fork or exec may have changed it. The
 * process that exited is a zombie until its parent waits for it or
 * k_proc_run returns; then the parent continues with the child's id in
 * its r0 (that is fork's return value in the parent).
 */
int k_proc_run(k_pid pid, uint32_t *exit_code, bool *faulted)
{
    struct k_proc *first = proc_slot(pid);
    if (!first || first->state != K_PROC_RUNNING) {
        return -2;
    }
    s_current = pid;
    struct k_proc *p = &s_procs[s_current];
    hal_mmu_user_switch(p->table);
    /* A local: the process that exits may be a forked child, and
     * hal_user_enter_ctx writes the code through the pointer it was
     * given. */
    uint32_t code = 0;
    int rc = hal_user_enter_ctx(&p->ctx, &code);
    for (;;) {
        /* The one that exited is the one that was running, which fork
         * may have changed since hal_user_enter was called. */
        p = &s_procs[s_current];
        p->faulted = (rc != 0);
        p->state = K_PROC_ZOMBIE;
        p->exit_code = code;
        k_file_exit(s_current);
        k_printf("[unix  ] proc %" PRIu32 " (%s) %s with code %" PRIu32 "\n", (uint32_t)s_current,
                 p->name, p->faulted ? "stopped by the kernel" : "exited", p->exit_code);
        if (s_current == pid) {
            *exit_code = p->exit_code;
            *faulted = p->faulted;
            s_current = K_PID_NONE;
            /* The caller's table is back; a child that is still a zombie
             * is reaped when the caller waits for it or never. */
            return rc;
        }
        /* A forked child exited: continue its parent where its fork was,
         * with the child's id as fork's result there. */
        k_pid child = s_current;
        k_pid parent_id = p->parent;
        struct k_proc *parent = proc_slot(parent_id);
        if (!parent) {
            hal_panic("k_proc: zombie %" PRIu32 " has no parent", (uint32_t)child);
        }
        s_current = parent_id;
        parent->ctx.r0 = child;
        hal_mmu_user_switch(parent->table);
        /* A frame of its own for the parent's next exit: the one the
         * first entry made is gone (this loop ran on top of it). */
        rc = hal_user_enter_ctx(&parent->ctx, &code);
    }
}

/* fork and wait ------------------------------------------------------------ */

bool k_proc_syscall(uint32_t nr, uint32_t a0, uint32_t *result)
{
    struct k_proc *cur = proc_slot(s_current);
    switch (nr) {
    case K_SYS_GETPID:
        *result = s_current;
        return true;
    case K_SYS_WAIT: {
        k_pid pid = a0;
        struct k_proc *child = proc_slot(pid);
        if (!child || child->parent != s_current || child->state != K_PROC_ZOMBIE) {
            *result = (uint32_t)-1;
            return true;
        }
        *result = child->exit_code;
        k_proc_reap(pid);
        return true;
    }
    case K_SYS_FORK: {
        if (!cur) {
            hal_panic("k_proc: fork outside k_proc_run");
        }
        k_pid pid = K_PID_NONE;
        for (k_pid i = 1; i < K_MAX_PROCS; i++) {
            if (s_procs[i].state == K_PROC_FREE) {
                pid = i;
                break;
            }
        }
        if (pid == K_PID_NONE) {
            *result = (uint32_t)-1;
            return true;
        }
        struct k_proc *child = &s_procs[pid];
        memset(child->table, 0, sizeof(child->table));
        /* Copy every section of the parent's low half into one of the
         * child's own: the descriptor holds the physical base address. */
        for (uint32_t i = 0; i < HAL_MMU_L1_ENTRIES / 2u; i++) {
            uint32_t desc = cur->table[i];
            if (desc == 0u) {
                continue;
            }
            uint32_t pa = k_proc_section_alloc();
            memcpy(kernel_va(pa), kernel_va(desc & 0xFFF00000u), K_PROC_SECTION);
            hal_mmu_user_map(child->table, i << 20, pa, K_PROC_SECTION);
        }
        child->name = cur->name;
        child->state = K_PROC_RUNNING;
        child->parent = s_current;
        child->arg = cur->arg;
        child->exit_code = 0;
        child->faulted = false;
        /* The child starts where its parent called fork: the same
         * registers (its own copy of the stack they point at), r0 = 0. */
        hal_user_ctx_save(&cur->ctx);
        child->ctx = cur->ctx;
        child->ctx.r0 = 0;
        /* Open files are inherited: the same descriptions, shared. */
        k_file_fork(s_current, pid);
        k_printf("[unix  ] proc %" PRIu32 " forked: proc %" PRIu32 "\n", (uint32_t)s_current,
                 (uint32_t)pid);
        /* The child runs first, on its own table. */
        s_current = pid;
        hal_mmu_user_switch(child->table);
        hal_user_ctx_load(&child->ctx);
        __builtin_unreachable();
    }
    default:
        (void)a0;
        return false;
    }
}

k_pid k_proc_current(void)
{
    return s_current;
}

void k_proc_reap(k_pid pid)
{
    struct k_proc *p = proc_slot(pid);
    if (!p || p->state != K_PROC_ZOMBIE) {
        return;
    }
    k_printf("[unix  ] proc %" PRIu32 " reaped\n", (uint32_t)pid);
    table_release(p->table);
    p->state = K_PROC_FREE;
    p->name = NULL;
}

int k_proc_exec(const char *path, uint32_t arg)
{
    struct k_proc *cur = proc_slot(s_current);
    k_vnode file;
    if (!cur || !k_vfs_lookup(path, &file) || file.kind != K_VNODE_FILE ||
        !k_elf_check(file.data, file.size, NULL)) {
        return -1;
    }
    /* The old image is gone only once the new one is known to be an ELF:
     * a failed exec leaves the calling program running, as in Unix. */
    table_release(cur->table);
    uint32_t entry = 0u;
    if (!proc_load(cur, &file, &entry)) {
        hal_panic("k_proc: exec %s: the ELF checked but did not load", path);
    }
    cur->name = file.name;
    cur->arg = arg;
    ctx_start(&cur->ctx, entry, arg);
    k_printf("[unix  ] proc %" PRIu32 " (%s): exec %" PRIu32 " bytes from %s\n",
             (uint32_t)s_current, cur->name, file.size, path);
    /* The same process, a new program: run it from its first
     * instruction, on the table just written. */
    hal_mmu_user_switch(cur->table);
    hal_user_ctx_load(&cur->ctx);
    __builtin_unreachable();
}
