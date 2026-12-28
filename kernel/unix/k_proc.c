/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * Processes (see k_proc.h). Read it in this order: the arena, the
 * loader's callback, spawn, the scheduler, then the system calls.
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
    K_PROC_RUNNING,   /* may be run by the scheduler */
    K_PROC_BLOCKED,   /* in wait for a child that has not exited */
    K_PROC_ZOMBIE,    /* exited, not reaped by its parent yet */
} k_proc_state;

struct k_proc {
    const char *name;
    k_proc_state state;
    k_pid parent;
    k_pid waiting;   /* the child a BLOCKED process waits for */
    uint32_t arg;
    uint32_t exit_code;
    bool faulted;
    /* Where the program resumes: written at spawn and exec for a program
     * that never ran, taken at fork for the child, and taken at every
     * switch since: yield, blocking wait, preemption. */
    hal_user_ctx ctx;
    uint32_t table[HAL_MMU_L1_ENTRIES] __attribute__((aligned(HAL_MMU_L1_ALIGN)));
};

static struct k_proc s_procs[K_MAX_PROCS];
static k_pid s_current = K_PID_NONE;
static k_pid s_last_run = K_PID_NONE;   /* the scheduler's round-robin mark */
/* Ticks since the running process got the CPU, and since boot. */
static uint32_t s_slice_ticks;
static uint32_t s_ticks_total;
/* One bit per section of the arena, set while allocated. 32 MB of 1 MB
 * sections is exactly one word, which is all the allocator is. */
static uint32_t s_arena_bits;
/* How many tables map each section: 1 for a private section, more after
 * a fork (copy-on-write), until the last table lets it go. */
static uint8_t s_section_refs[32u];

/* The arena ---------------------------------------------------------------- */

static uint32_t section_index(uint32_t pa)
{
    return (pa - K_PROC_ARENA_PA) / K_PROC_SECTION;
}

uint32_t k_proc_section_alloc(void)
{
    for (uint32_t i = 0; i < 32u; i++) {
        if ((s_arena_bits & (1u << i)) == 0u) {
            s_arena_bits |= 1u << i;
            s_section_refs[i] = 1u;
            return K_PROC_ARENA_PA + i * K_PROC_SECTION;
        }
    }
    hal_panic("k_proc: arena full");
}

/* One table stops mapping `pa` (exit, exec): the section is given back
 * only when no other table maps it. */
void k_proc_section_free(uint32_t pa)
{
    if (pa < K_PROC_ARENA_PA || pa >= K_PROC_ARENA_END) {
        return;
    }
    uint32_t i = section_index(pa);
    if (s_section_refs[i] > 1u) {
        s_section_refs[i]--;
        return;
    }
    s_section_refs[i] = 0u;
    s_arena_bits &= ~(1u << i);
}

/* Gives back every section the table maps, then empties the table: what
 * happens to an address space when its process exits or execs. */
static void table_release(uint32_t *table)
{
    for (uint32_t i = 0; i < HAL_MMU_L1_ENTRIES / 2u; i++) {
        uintptr_t va, pa;
        bool writable;
        if (hal_mmu_user_entry(table, (unsigned)i, &va, &pa, &writable)) {
            k_proc_section_free((uint32_t)pa);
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
    p->waiting = K_PID_NONE;
    p->arg = arg;
    ctx_start(&p->ctx, entry, arg);
    k_printf("[unix  ] proc %" PRIu32 " (%s): %s, %" PRIu32 " bytes, entry %#" PRIx32 "\n",
             (uint32_t)pid, p->name, path, file.size, entry);
    return pid;
}

/* The scheduler ------------------------------------------------------------
 *
 * A process runs from its saved context: the one ctx_start wrote for a
 * program that never ran, or the one taken at its last system call or
 * preemption. hal_user_enter_ctx returns when the process that was
 * running stops: it exited, it faulted, or the kernel took the CPU away
 * (HAL_USER_SUSPENDED: a yield, a wait with nothing to collect yet, or
 * a timer preemption). The loop then takes the next process in
 * round-robin order that is RUNNING, and runs it; it returns when no
 * process is RUNNING any more, which is when the family k_proc_run
 * started has all exited (a parent that exits before its children does
 * not stop them).
 *
 * A program reaches the kernel through a system call, a fault or an
 * interrupt; the first two come back through hal_user_enter_ctx's
 * return value, the third through hal_user_preempt (below) when the
 * slice is up, and that too comes back as HAL_USER_SUSPENDED. So there
 * is exactly one place a process is suspended (its context) and one
 * place it is resumed: here.
 */
static k_pid pick_next(void);

int k_proc_run(k_pid pid, uint32_t *exit_code, bool *faulted)
{
    struct k_proc *first = proc_slot(pid);
    if (!first || first->state != K_PROC_RUNNING) {
        return -2;
    }
    s_current = K_PID_NONE;
    for (;;) {
        k_pid next = pick_next();
        if (next == K_PID_NONE) {
            break;
        }
        struct k_proc *p = &s_procs[next];
        s_current = next;
        s_slice_ticks = 0u;
        hal_mmu_user_switch(p->table);
        /* A local: the process that stops is the one that was running. */
        uint32_t code = 0;
        int rc = hal_user_enter_ctx(&p->ctx, &code);
        if (rc == HAL_USER_SUSPENDED) {
            /* Its state says what it is waiting for; the registers are
             * where the kernel put them at the switch. */
            s_current = K_PID_NONE;
            continue;
        }
        p->faulted = (rc == HAL_USER_FAULTED);
        p->state = K_PROC_ZOMBIE;
        p->exit_code = code;
        k_file_exit(next);
        k_printf("[unix  ] proc %" PRIu32 " (%s) %s with code %" PRIu32 "\n", (uint32_t)next,
                 p->name, p->faulted ? "stopped by the kernel" : "exited", p->exit_code);
        /* A parent blocked in wait for this one wakes with the code. */
        struct k_proc *parent = proc_slot(p->parent);
        if (parent && parent->state == K_PROC_BLOCKED && parent->waiting == next) {
            parent->ctx.r0 = code;
            parent->state = K_PROC_RUNNING;
            parent->waiting = K_PID_NONE;
        }
        s_current = K_PID_NONE;
    }
    struct k_proc *done = proc_slot(pid);
    *exit_code = done->exit_code;
    *faulted = done->faulted;
    return done->faulted ? -1 : 0;
}

/* The next process to run: the first RUNNING one after the one that
 * ran last, wrapping around, with the one that ran last last of all (it
 * is the only candidate when nothing else can run); the table is small
 * enough to scan. */
static k_pid pick_next(void)
{
    for (unsigned n = 1u; n <= K_MAX_PROCS; n++) {
        k_pid i = (k_pid)((s_last_run + n) % K_MAX_PROCS);
        if (i != K_PID_NONE && s_procs[i].state == K_PROC_RUNNING) {
            s_last_run = i;
            return i;
        }
    }
    return K_PID_NONE;
}

/* The kernel's tick: counts the slice of the process that runs. Called
 * from the tick interrupt, also while a program runs. */
void k_proc_tick(void)
{
    s_slice_ticks++;
    s_ticks_total++;
}

uint32_t k_proc_ticks(void)
{
    return s_ticks_total;
}

/* The HAL hands over the registers of the program an interrupt hit;
 * when its slice is up, the kernel keeps them and takes the CPU away. */
bool hal_user_preempt(const hal_user_ctx *saved)
{
    struct k_proc *cur = proc_slot(s_current);
    if (!cur || cur->state != K_PROC_RUNNING || s_slice_ticks < K_PROC_QUOTA_TICKS) {
        return false;
    }
    cur->ctx = *saved;
    s_slice_ticks = 0u;
    k_printf("[unix  ] proc %" PRIu32 " (%s) preempted at tick %" PRIu32 "\n", (uint32_t)s_current,
             cur->name, s_ticks_total);
    return true;
}

/* Suspend the calling process: its registers are in its context and
 * the kernel's loop takes it from there. Never returns. */
static void suspend_current(void)
{
    struct k_proc *cur = proc_slot(s_current);
    hal_user_ctx_save(&cur->ctx);
    hal_user_resume(HAL_USER_SUSPENDED, 0);
}

/* Copy on write (see fork): a write to a section the process maps
 * read-only. More than one table maps it: a new section holds the copy
 * for the writer, the shared one loses a table. One table left (the
 * other side copied first): the section is the writer's own, made
 * writable where it is. Either way the instruction is retried. */
bool hal_user_fault(uint32_t far, bool write)
{
    struct k_proc *cur = proc_slot(s_current);
    if (!cur || !write || far >= 0x80000000u) {
        return false;
    }
    uintptr_t va, pa;
    bool writable;
    if (!hal_mmu_user_entry(cur->table, far >> 20, &va, &pa, &writable) || writable ||
        pa < K_PROC_ARENA_PA || pa >= K_PROC_ARENA_END) {
        return false;
    }
    uint32_t i = section_index((uint32_t)pa);
    if (s_section_refs[i] == 1u) {
        /* Only this table maps the section now: the other side copied
         * and let it go, leaving this entry read-only. The section is
         * the writer's own; nothing to copy, the entry is made writable. */
        hal_mmu_user_protect(cur->table, va, K_PROC_SECTION, true);
        hal_mmu_tlb_flush();
        return true;
    }
    if (s_section_refs[i] == 0u) {
        return false;
    }
    /* Two tables or more: the writer gets a section of its own with the
     * bytes, and the shared section loses this table. */
    uint32_t own = k_proc_section_alloc();
    memcpy(kernel_va(own), kernel_va((uint32_t)pa), K_PROC_SECTION);
    s_section_refs[i]--;
    hal_mmu_user_map(cur->table, va, own, K_PROC_SECTION);
    hal_mmu_tlb_flush();
    k_printf("[unix  ] proc %" PRIu32 " (%s): copy on write at %#" PRIx32 "\n", (uint32_t)s_current,
             cur->name, (uint32_t)va);
    return true;
}

/* fork, wait, yield --------------------------------------------------------- */

bool k_proc_syscall(uint32_t nr, uint32_t a0, uint32_t *result)
{
    struct k_proc *cur = proc_slot(s_current);
    switch (nr) {
    case K_SYS_GETPID:
        *result = s_current;
        return true;
    case K_SYS_TICKS:
        *result = s_ticks_total;
        return true;
    case K_SYS_YIELD:
        (void)a0;
        if (cur) {
            suspend_current();
        }
        *result = 0;
        return true;
    case K_SYS_WAIT: {
        k_pid pid = a0;
        struct k_proc *child = proc_slot(pid);
        if (!child || child->parent != s_current) {
            *result = (uint32_t)-1;
            return true;
        }
        if (child->state != K_PROC_ZOMBIE) {
            /* Nothing to collect yet: the parent sleeps until the child
             * exits and the scheduler wakes it with the code in r0. */
            cur->waiting = pid;
            cur->state = K_PROC_BLOCKED;
            suspend_current();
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
        /* Copy on write: the child maps the parent's sections, the same
         * physical memory, and both tables mark them read-only in user
         * mode. The first write from either side faults (hal_user_fault,
         * below) and only that section is copied. The text, which nobody
         * writes, is never copied at all. */
        for (uint32_t i = 0; i < HAL_MMU_L1_ENTRIES / 2u; i++) {
            uintptr_t va, pa;
            bool writable;
            if (!hal_mmu_user_entry(cur->table, (unsigned)i, &va, &pa, &writable)) {
                continue;
            }
            hal_mmu_user_map(child->table, va, pa, K_PROC_SECTION);
            hal_mmu_user_protect(child->table, va, K_PROC_SECTION, false);
            if (writable) {
                hal_mmu_user_protect(cur->table, va, K_PROC_SECTION, false);
                s_section_refs[section_index((uint32_t)pa)]++;
            }
        }
        /* The parent's table is the one the CPU uses: it changed. */
        hal_mmu_tlb_flush();
        child->name = cur->name;
        child->state = K_PROC_RUNNING;
        child->parent = s_current;
        child->waiting = K_PID_NONE;
        child->arg = cur->arg;
        child->exit_code = 0;
        child->faulted = false;
        /* The child starts where its parent called fork: the same
         * registers (its own copy of the stack they point at), r0 = 0,
         * which is fork's result there. The parent's fork returns the
         * child's id, and the scheduler runs the child at the next
         * switch: a yield, a blocking wait or the end of a slice. */
        hal_user_ctx_save(&child->ctx);
        child->ctx.r0 = 0;
        /* Open files are inherited: the same descriptions, shared. */
        k_file_fork(s_current, pid);
        k_printf("[unix  ] proc %" PRIu32 " forked: proc %" PRIu32 "\n", (uint32_t)s_current,
                 (uint32_t)pid);
        *result = pid;
        return true;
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
    /* The same process, a new program: back to the scheduler's loop,
     * which runs it on the table just written, from its first
     * instruction. */
    hal_user_resume(HAL_USER_SUSPENDED, 0);
    __builtin_unreachable();
}
