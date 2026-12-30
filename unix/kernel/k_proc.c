/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * Processes (see k_proc.h). Read it in this order: pages, the
 * loader's callback, spawn, the scheduler, then the system calls.
 */

#include <inttypes.h>

#include <unix/kernel/k_proc.h>

#include <hal/hal.h>
#include <unix/kernel/k_cache.h>
#include <unix/kernel/k_elf.h>
#include <unix/kernel/k_errno.h>
#include <unix/kernel/k_file.h>
#include <unix/kernel/k_page.h>
#include <unix/kernel/k_user.h>
#include <unix/kernel/k_vfs.h>
#include <lib/string.h>

typedef enum {
    K_PROC_FREE,
    K_PROC_RUNNING,   /* may be run by the scheduler */
    K_PROC_BLOCKED,   /* in wait for a child that has not exited, or asleep */
    K_PROC_ZOMBIE,    /* exited, not reaped by its parent yet */
} k_proc_state;

/* An address space: a level-1 table and a count of the processes that
 * run in it. A process of its own counts one; a thread (k_proc_thread)
 * runs in its creator's space, which counts one more, so the pages are
 * given back when the last of them exits, not before. */
/* A file mapped into a space: the vnode (a copy), where the pages are,
 * which page of the file the first one is, and whether writes go back
 * to the file (shared) or stay in the space (private). */
struct k_fmap {
    k_vnode file;
    uint32_t start;
    uint32_t pages;
    uint32_t offset;
    bool shared;
    bool used;
};
#define K_SPACE_FMAPS 4u

struct k_space {
    uint32_t table[HAL_MMU_L1_ENTRIES] __attribute__((aligned(HAL_MMU_L1_ALIGN)));
    uint32_t refs;
    uint32_t mmap_next;   /* where the next anonymous mapping goes */
    uint32_t stack_next;  /* where the next thread stack goes */
    uint32_t brk;         /* the program's break: the end of sbrk's memory */
    uint32_t brk_end;     /* the end of the last page mapped for it */
    /* Files mapped into the space (mmap of a descriptor): the pages
     * are read from the file when they are first touched (hal_user_fault,
     * fmap_fill); a private mapping's writes stay in this space (the page
     * is read-only, and the write fault copies it as fork's pages are
     * copied), a shared mapping's pages are written back through the
     * vnode at munmap and when the space is released. A record does not
     * keep its file: it holds a copy of the vnode, and nothing else. */
    struct k_fmap fmaps[K_SPACE_FMAPS];
};

struct k_proc {
    const char *name;
    k_proc_state state;
    k_pid parent;
    k_pid waiting;        /* the child a BLOCKED process waits for, or K_PID_ANY */
    uint32_t wait_status; /* waitpid: the user address to write the code to, 0 none */
    uint32_t wake_tick;   /* 0: not asleep; else the tick sleep ends at */
    bool restart;         /* blocked in a call (k_proc_block): run the call again when woken */
    uint32_t futex_va;    /* blocked in futex wait: the user address it waits on (0 otherwise) */
    bool futex_woken;     /* a futex wake chose it: the restarted wait answers 0 at once */
    bool call_timed_out;  /* a blocking call with a time limit was woken by the tick, not by what it waited for */
    uint32_t sleep_until_ms; /* nanosleep: the hal_millis() reading the call may end at (a call made again reads it) */
    bool detached;        /* a thread nobody will collect: reaped as it ends (k_proc_detach) */
    uint32_t arg;
    uint32_t exit_code;
    bool faulted;
    uint32_t thread_stack; /* a thread: where its stack pages are mapped (0 otherwise); its block is the page under them */
    uint32_t tls;          /* the user address of the thread's own block (k_proc.h), where r9 points */
    struct k_space *space;
    /* Where the program resumes: written at spawn and exec for a program
     * that never ran, taken at fork for the child, and taken at every
     * switch since: yield, blocking wait, preemption. */
    hal_user_ctx ctx;
    /* Signals (k_proc.h): pending and blocked sets, the action per
     * number, the trampoline a handler returns into, and the alarm. A
     * handler runs over sig_ctx, the context it interrupted. */
    uint32_t sig_pending;
    uint32_t sig_mask;
    uint32_t sig_saved_mask;
    uint32_t sig_handler[K_SIG_MAX + 1u];
    uint32_t sig_tramp;
    uint32_t alarm_tick;   /* 0: none; else the tick SIGALRM is sent at */
    hal_user_ctx sig_ctx;
    uint32_t killed_by;    /* the signal the process ends by, 0 none */
    /* The working directory (k_proc.h): a clean absolute path, "/" at
     * spawn, copied at fork, kept over exec. */
    char cwd[K_VFS_PATH_MAX + 1u];
};

static void sig_reset(struct k_proc *p);
static void sig_exec(struct k_proc *p);

static struct k_proc s_procs[K_MAX_PROCS];
static struct k_space s_spaces[K_MAX_PROCS];
static k_pid s_current = K_PID_NONE;
static k_pid s_last_run = K_PID_NONE;   /* the scheduler's round-robin mark */
/* Ticks since the running process got the CPU, and since boot. */
static uint32_t s_slice_ticks;
static uint32_t s_ticks_total;
static uint32_t s_idle_stops;       /* tickless sleeps the idle loop took */
static uint32_t s_idle_ticks;       /* ticks that passed with the tick stopped */

static struct k_space *space_alloc(void)
{
    for (uint32_t i = 0; i < K_MAX_PROCS; i++) {
        if (s_spaces[i].refs == 0u) {
            s_spaces[i].refs = 1u;
            s_spaces[i].mmap_next = K_PROC_MMAP_VA;
            s_spaces[i].stack_next = K_PROC_THREAD_STACK_VA;
            return &s_spaces[i];
        }
    }
    hal_panic("k_proc: out of address spaces");
}

/* Pages --------------------------------------------------------------------
 *
 * A process's memory is the pages of the arena (k_page.h) that its table
 * maps. The allocator counts the tables that map a page, so two calls
 * here are all the bookkeeping: map a fresh page (k_page_alloc) and give
 * one back (k_page_release, true when the page is really free). A fork
 * maps the parent's pages in the child's table and counts one more
 * table per page (k_page_share); the first write then copies.
 */

/* Gives back every page the table maps, then empties the table: what
 * happens to an address space when its process exits or execs. Pages
 * another process still maps stay (the count just drops). */
static void table_release(uint32_t *table)
{
    uintptr_t va = 0u, pa;
    bool writable;
    while (hal_mmu_user_next_page(table, &va, &pa, &writable)) {
        (void)k_page_release((uint32_t)pa);
        va += HAL_MMU_PAGE;
    }
    hal_mmu_user_table_clear(table);
}

/* The kernel's own address for a physical address (ADR 0004: bit 31). */
static void *kernel_va(uint32_t pa)
{
    return (void *)(uintptr_t)(pa | 0x80000000u);
}

/* Maps the pages a segment covers, copies the file bytes into them and
 * zeroes the rest (the program's .bss). A page at the edge of two
 * segments is mapped twice, the second mapping replacing the first, and
 * the copy writes only the bytes in this segment: the page is zeroed
 * before, so the other segment's bytes come back when it is its turn. */
/* The highest byte a segment of the program being loaded covers: the
 * break (sbrk) starts above it. */
static uint32_t s_load_top;

/* What a segment's bytes come from: the vnode the kernel looked up, and
 * whether its bytes are in place (a ROM image) or read through the
 * vnode's read function (a RAM or disk file system). */
struct load_src {
    uint32_t *table;
    const k_vnode *file;
};

/* Reads `n` bytes of the program at `off` into a kernel buffer through
 * the page cache when the file can be held in it, else through the
 * vnode, as far as the file goes. */
static int read_file_bytes(const k_vnode *file, uint32_t off, uint8_t *buf, uint32_t n)
{
    uint32_t done = 0u;
    if (k_cacheable(file)) {
        return k_cache_read(file, off, buf, n);
    }
    while (done < n) {
        int got = file->read(file, off + done, buf + done, n - done);
        if (got <= 0) {
            break;
        }
        done += (uint32_t)got;
    }
    return (int)done;
}

/* The reader k_elf_load_file reads a program's headers through. */
static int elf_read(void *ctx, uint32_t off, uint8_t *buf, uint32_t n)
{
    return read_file_bytes(((struct load_src *)ctx)->file, off, buf, n);
}

static bool load_segment(void *ctx, uint32_t va, uint32_t file_off, const uint8_t *src,
                         uint32_t filesz, uint32_t memsz)
{
    struct load_src *from = ctx;
    uint32_t *table = from->table;
    if (va >= 0x80000000u || memsz == 0u) {
        k_printf("k_proc: segment at %#" PRIx32 " is not a user segment\n", va);
        return false;
    }
    if (va + memsz > s_load_top) {
        s_load_top = va + memsz;
    }
    uint32_t first = va & ~(K_PAGE - 1u);
    uint32_t last = (va + memsz - 1u) & ~(K_PAGE - 1u);
    for (uint32_t page = first; page <= last; page += K_PAGE) {
        uint32_t pa = k_page_alloc();
        hal_mmu_user_map(table, page, pa, K_PAGE);
        uint32_t start = page < va ? va : page;
        uint32_t end = va + memsz;
        if (end > page + K_PAGE) {
            end = page + K_PAGE;
        }
        uint8_t *dst = (uint8_t *)kernel_va(pa + (start - page));
        uint32_t n = end - start;
        uint32_t in_file = (va + filesz > start) ? (va + filesz - start) : 0u;
        if (in_file > n) {
            in_file = n;
        }
        if (src != NULL) {
            memcpy(dst, src + (start - va), in_file);
        } else if (read_file_bytes(from->file, file_off + (start - va), dst, in_file) != (int)in_file) {
            k_printf("k_proc: the program's bytes at %" PRIu32 " could not be read\n",
                     file_off + (start - va));
            return false;
        }
        memset(dst + in_file, 0, n - in_file);
    }
    return true;
}

/* spawn -------------------------------------------------------------------- */

/* Maps `pages` zeroed pages at the space's next free mapping address,
 * which moves up by them; returns the first address. This is mmap with
 * nothing mapped from a file: anonymous memory, a program's heap. */
uint32_t k_proc_space_map(struct k_space *space, uint32_t pages)
{
    uint32_t va = space->mmap_next;
    for (uint32_t i = 0; i < pages; i++) {
        hal_mmu_user_map(space->table, va + i * K_PAGE, k_page_alloc(), K_PAGE);
    }
    space->mmap_next += pages * K_PAGE;
    return va;
}

/* Loads the ELF the vnode holds into the process's fresh table, with the
 * stack pages mapped first; the entry is in *entry. */
static bool proc_load(struct k_proc *p, const k_vnode *file, uint32_t *entry)
{
    uint32_t *table = p->space->table;
    for (uint32_t i = 0; i < K_PROC_STACK_PAGES; i++) {
        hal_mmu_user_map(table, K_PROC_STACK_VA + i * K_PAGE, k_page_alloc(), K_PAGE);
    }
    /* The thread's own block, under the stack (k_proc.h). */
    hal_mmu_user_map(table, K_PROC_TLS_VA, k_page_alloc(), K_PAGE);
    p->tls = K_PROC_TLS_VA;
    s_load_top = 0u;
    k_elf_info info;
    struct load_src from = {table, file};
    /* A file whose bytes are in place (k_romfs.c) is loaded from them; any
     * other file (k_ramfs.c, k_diskfs.c) is read through its vnode, a page
     * at a time into the pages the segment gets. */
    bool ok = (file->data != NULL) ? k_elf_load(file->data, file->size, load_segment, &from, &info)
                                  : k_elf_load_file(elf_read, &from, file->size, load_segment, &from, &info);
    if (!ok) {
        table_release(table);
        return false;
    }
    *entry = info.entry;
    /* The break starts at the end of the program's last segment, rounded
     * up to a word; the pages mapped for it start at the next page
     * boundary, so the segment's own last page is not mapped twice. */
    p->space->brk = (s_load_top + 3u) & ~3u;
    p->space->brk_end = (p->space->brk + K_PAGE - 1u) & ~(K_PAGE - 1u);
    return true;
}

/* Writes kernel bytes to a user address of a table the kernel has just
 * built (a new program's stack): page by page, through each page's
 * physical address. The caller has mapped every page it writes to. */
static void user_write(uint32_t *table, uint32_t va, const void *src, uint32_t n)
{
    const uint8_t *from = src;
    while (n != 0u) {
        uint32_t page = va & ~(K_PAGE - 1u);
        uint32_t off = va - page;
        uint32_t chunk = K_PAGE - off < n ? K_PAGE - off : n;
        uintptr_t pa;
        bool writable;
        if (!hal_mmu_user_page(table, page, &pa, &writable)) {
            hal_panic("k_proc: write to an unmapped stack page at %#" PRIx32, va);
        }
        memcpy((uint8_t *)kernel_va((uint32_t)pa) + off, from, chunk);
        va += chunk;
        from += chunk;
        n -= chunk;
    }
}

/* The registers a program starts with: r0 and r1 as given (arg and 0
 * for spawn and exec; the argument count and the array for execve), sp
 * at the top of the stack pages, r9 at the thread's block (errno lives
 * there), lr 0 (a return from user_main is a fault), user mode with
 * interrupts enabled, Thumb if the entry says so. */
static void ctx_start(hal_user_ctx *ctx, uint32_t entry, uint32_t a0, uint32_t a1, uint32_t sp)
{
    memset(ctx, 0, sizeof(*ctx));
    ctx->r0 = a0;
    ctx->r1 = a1;
    ctx->r9 = K_PROC_TLS_VA;
    ctx->sp_usr = sp;
    ctx->pc = entry & ~1u;
    ctx->cpsr = 0x10u | ((entry & 1u) ? 0x20u : 0u);
}

/* The registers a thread starts with: a0 and a1 in r0 and r1, sp at the
 * top of the stack the kernel mapped for it, r9 at the thread's block
 * under it. */
static void ctx_thread(hal_user_ctx *ctx, uint32_t entry, uint32_t a0, uint32_t a1, uint32_t sp,
                       uint32_t tls)
{
    memset(ctx, 0, sizeof(*ctx));
    ctx->r0 = a0;
    ctx->r1 = a1;
    ctx->r9 = tls;
    ctx->sp_usr = sp;
    ctx->pc = entry & ~1u;
    ctx->cpsr = 0x10u | ((entry & 1u) ? 0x20u : 0u);
}

static struct k_proc *proc_slot(k_pid pid)
{
    return (pid > 0u && pid < K_MAX_PROCS) ? &s_procs[pid] : NULL;
}

/* A free process slot, or K_PID_NONE when the table is full. */
static k_pid proc_slot_free(void)
{
    for (k_pid i = 1; i < K_MAX_PROCS; i++) {
        if (s_procs[i].state == K_PROC_FREE) {
            return i;
        }
    }
    return K_PID_NONE;
}

/* Whether the file is a program this kernel can run: an ELF of the right
 * kind, checked through its bytes in place or through its vnode. */
static bool is_program(const k_vnode *file)
{
    struct load_src from = {NULL, file};
    if (file->data != NULL) {
        return k_elf_check(file->data, file->size, NULL);
    }
    return file->read != NULL && k_elf_check_file(elf_read, &from, file->size, NULL);
}

k_pid k_proc_spawn(const char *path, uint32_t arg)
{
    k_vnode file;
    if (!k_vfs_lookup(path, "/", &file) || file.kind != K_VNODE_FILE || !is_program(&file)) {
        k_printf("k_proc: %s is not a program\n", path);
        return K_PID_NONE;
    }
    k_pid pid = proc_slot_free();
    if (pid == K_PID_NONE) {
        k_printf("k_proc: table full, %s not started\n", path);
        return K_PID_NONE;
    }
    struct k_proc *p = &s_procs[pid];
    p->space = space_alloc();
    uint32_t entry = 0u;
    if (!proc_load(p, &file, &entry)) {
        p->space->refs = 0u;
        return K_PID_NONE;
    }
    p->name = file.name;
    p->state = K_PROC_RUNNING;
    p->parent = K_PID_NONE;
    p->waiting = K_PID_NONE;
    p->wake_tick = 0u;
    p->restart = false;
    p->futex_va = 0u;
    p->futex_woken = false;
    p->call_timed_out = false;
    p->detached = false;
    p->wait_status = 0u;
    p->thread_stack = 0u;
    strcpy(p->cwd, "/");
    sig_reset(p);
    ctx_start(&p->ctx, entry, arg, 0u, K_PROC_STACK_TOP);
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
static void proc_exit(k_pid next, uint32_t code, bool faulted);
static int signal_take(struct k_proc *p);
static void alarms_due(void);
static uint32_t alarm_next(void);
static bool syscall_handle(uint32_t nr, uint32_t a0, uint32_t a1, uint32_t a2, uint32_t *result);

void k_proc_call_result(int32_t result)
{
    struct k_proc *cur = proc_slot(s_current);
    if (result < 0 && cur != NULL && cur->tls != 0u) {
        /* The reason the failing kernel function left, or EINVAL when it
         * left none: the call's arguments were refused. */
        int code = (k_errno != 0) ? k_errno : EINVAL;
        k_user_out(cur->tls + K_TLS_ERRNO, (const uint8_t *)&code, (uint32_t)sizeof(code));
    }
    k_errno = 0;
}
static void sig_reset(struct k_proc *p);
static void sig_exec(struct k_proc *p);

/* Makes RUNNING every process whose tick came (a sleep, or the time
 * limit of a call blocked with one: k_proc_block_until). A process
 * blocked inside a call has it made again, with the flag k_proc_timed_out
 * reads (as k_proc_wake makes a woken call again); a sleeping one just
 * runs on. Called with the ticks counted, from the tick interrupt and
 * from the scheduler's loop after a tickless sleep. */
static void wake_sleepers(void)
{
    for (k_pid i = 1; i < K_MAX_PROCS; i++) {
        if (s_procs[i].state == K_PROC_BLOCKED && s_procs[i].wake_tick != 0u &&
            (int32_t)(s_ticks_total - s_procs[i].wake_tick) >= 0) {
            s_procs[i].wake_tick = 0u;
            if (s_procs[i].restart) {
                s_procs[i].restart = false;
                s_procs[i].futex_va = 0u;
                s_procs[i].call_timed_out = true;
                hal_user_ctx_restart(&s_procs[i].ctx);
            }
            s_procs[i].state = K_PROC_RUNNING;
        }
    }
}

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
            /* Nothing can run. A process asleep until a tick keeps the
             * loop alive: the next tick wakes it (k_proc_tick) and it
             * is RUNNING then. */
            bool asleep = false;
            for (k_pid i = 1; i < K_MAX_PROCS; i++) {
                asleep = asleep || (s_procs[i].state == K_PROC_BLOCKED && s_procs[i].wake_tick != 0u) ||
                          s_procs[i].alarm_tick != 0u;
            }
            if (asleep) {
                s_current = K_PID_NONE;
                /* Nothing runs and a process sleeps until a tick: the
                 * tick is stopped and the one-shot timer sleeps until
                 * the earliest wake, so the CPU wakes once instead of
                 * once per tick. */
                uint32_t next = ~0u;
                for (k_pid i = 1; i < K_MAX_PROCS; i++) {
                    if (s_procs[i].state == K_PROC_BLOCKED && s_procs[i].wake_tick != 0u) {
                        uint32_t left = s_procs[i].wake_tick - s_ticks_total;
                        if (left < next) {
                            next = left;
                        }
                    }
                }
                if (next == 0u) {
                    next = 1u;
                }
                /* Interrupts are masked here on purpose: the one-shot
                 * must fire while nobody can take it, or its handler would
                 * count the sleep as a tick before hal_tick_wake reads
                 * the counter. The tick that fired just before the mask
                 * is pending and stops nothing. An alarm is a deadline
                 * too, kept outside the sleeping processes: without it
                 * the tick would be stopped through the alarm. */
                uint32_t alarm = alarm_next();
                if (alarm != 0u && alarm < next) {
                    next = alarm;
                }
                hal_irq_disable();
                bool stopped = hal_tick_sleep(next);
                hal_wait_for_interrupt();
                uint32_t elapsed = hal_tick_wake();
                if (stopped) {
                    s_idle_stops++;
                    s_idle_ticks += elapsed;
                }
                if (stopped && elapsed != 0u) {
                    s_ticks_total += elapsed;
                    wake_sleepers();
                    alarms_due();
                }
                /* Let in whatever became pending while we slept: the
                 * tick that fired just before the stop, a console line,
                 * and the latched interrupt of the one-shot itself,
                 * which the timer handler acknowledges without a tick
                 * (the ticks were counted above). */
                hal_irq_enable();
                continue;
            }
            break;
        }
        struct k_proc *p = &s_procs[next];
        s_current = next;
        s_slice_ticks = 0u;
        hal_mmu_user_switch(p->space->table);
        /* A signal taken now: a handler is set up in the context the
         * program is entered with below, or the default action ends it
         * here, before it runs again. */
        int taken = signal_take(p);
        if (taken < 0) {
            proc_exit(next, 128u + p->killed_by, false);
            s_current = K_PID_NONE;
            continue;
        }
        /* A local: the process that stops is the one that was running. */
        uint32_t code = 0;
        int rc = hal_user_enter_ctx(&p->ctx, &code);
        if (rc == HAL_USER_SUSPENDED) {
            /* Its state says what it is waiting for; the registers are
             * where the kernel put them at the switch. */
            s_current = K_PID_NONE;
            continue;
        }
        proc_exit(next, code, rc == HAL_USER_FAULTED);
        s_current = K_PID_NONE;
    }
    struct k_proc *done = proc_slot(pid);
    *exit_code = done->exit_code;
    *faulted = done->faulted;
    return done->faulted ? -1 : 0;
}

/* A process has ended with `code` (a fault: the kernel stopped it): it
 * is a zombie until its parent collects it, its open files close, and
 * a parent blocked in wait for it wakes. */
static void proc_exit(k_pid next, uint32_t code, bool faulted)
{
    struct k_proc *p = &s_procs[next];
    p->faulted = faulted;
    p->state = K_PROC_ZOMBIE;
    p->exit_code = code;
    k_file_exit(next);
    if (p->killed_by != 0u) {
        k_printf("[unix  ] proc %" PRIu32 " (%s) killed by signal %" PRIu32 "\n", (uint32_t)next,
                 p->name, p->killed_by);
    } else {
        k_printf("[unix  ] proc %" PRIu32 " (%s) %s with code %" PRIu32 "\n", (uint32_t)next,
                 p->name, p->faulted ? "stopped by the kernel" : "exited", p->exit_code);
    }
    if (p->thread_stack != 0u && p->detached) {
        /* A detached thread: nobody collects it, so it is reaped as it
         * ends (its block and stack go back; the space stays for the
         * processes still in it), and a parent blocked in wait is left
         * waiting: there is nothing here for it. */
        k_proc_reap(next);
        return;
    }
        /* A parent blocked in wait for this one wakes with the code. The
         * wait does not run again (hal_user_resume does not return into
         * the call that suspended), so the child is reaped here and now:
         * the parent has its code, and the slot, the pages and the
         * open files are given back while the kernel is here.
         *
         * A waitpid that asked for the code to be written to its memory
         * is different: the write must go through the waiter's own
         * page tables and copy on write, and the CPU is using the
         * table of the process that just ended. So that waiter makes
         * its call again instead (restart, as a pipe wake does): it
         * finds the zombie, writes the code itself and reaps it. */
        struct k_proc *parent = proc_slot(p->parent);
        if (parent && parent->state == K_PROC_BLOCKED &&
            (parent->waiting == next || parent->waiting == K_PID_ANY)) {
            if (parent->wait_status != 0u) {
                parent->restart = false;
                hal_user_ctx_restart(&parent->ctx);
            } else {
                parent->ctx.r0 = code;
                k_proc_reap(next);
            }
            parent->state = K_PROC_RUNNING;
            parent->waiting = K_PID_NONE;
        }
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

/* The kernel's tick: counts the slice of the process that runs, and
 * wakes the processes whose sleep, or whose call's time limit, is over
 * (wake_sleepers). Called from the tick interrupt, also while a
 * program runs; waking is one write, the scheduler's loop does the
 * rest. */
void k_proc_tick(void)
{
    s_slice_ticks++;
    s_ticks_total++;
    alarms_due();
    wake_sleepers();
}

uint32_t k_proc_ticks(void)
{
    return s_ticks_total;
}

void k_proc_idle_stats(uint32_t *stops, uint32_t *ticks)
{
    *stops = s_idle_stops;
    *ticks = s_idle_ticks;
}

/* Signals and alarms ------------------------------------------------------- */

static uint32_t sig_bit(uint32_t sig)
{
    return 1u << sig;
}

static bool sig_valid(uint32_t sig)
{
    return sig >= 1u && sig <= K_SIG_MAX;
}

/* A new process or thread: nothing pending, nothing blocked, every
 * signal at its default action, no alarm. */
static void sig_reset(struct k_proc *p)
{
    p->sig_pending = 0u;
    p->sig_mask = 0u;
    p->sig_saved_mask = 0u;
    p->sig_tramp = 0u;
    p->alarm_tick = 0u;
    p->killed_by = 0u;
    for (uint32_t s = 0u; s <= K_SIG_MAX; s++) {
        p->sig_handler[s] = K_SIG_DFL;
    }
}

/* A new program in the same process (exec): what it inherited as ignored
 * stays ignored; a handler is the old image's code and is back at the
 * default action. The alarm and the pending signals survive, as in Unix. */
static void sig_exec(struct k_proc *p)
{
    for (uint32_t s = 0u; s <= K_SIG_MAX; s++) {
        if (p->sig_handler[s] != K_SIG_IGN) {
            p->sig_handler[s] = K_SIG_DFL;
        }
    }
    p->sig_tramp = 0u;
    p->sig_mask = 0u;
    p->sig_saved_mask = 0u;
}

void k_proc_signal(k_pid pid, uint32_t sig)
{
    struct k_proc *p = proc_slot(pid);
    if (!p || !sig_valid(sig) || p->state == K_PROC_FREE || p->state == K_PROC_ZOMBIE) {
        return;
    }
    if (sig != K_SIG_KILL && p->sig_handler[sig] == K_SIG_IGN) {
        return;
    }
    p->sig_pending |= sig_bit(sig);
    if (sig == K_SIG_KILL && p->state == K_PROC_BLOCKED) {
        /* It ends when the kernel's loop takes it next: the sleep or the
         * wait it was in is over, and it is not resumed there. */
        p->wake_tick = 0u;
        p->waiting = K_PID_NONE;
        p->restart = false;
        p->state = K_PROC_RUNNING;
    }
}

/* Takes one signal `p` can take now: 0 when there is none, 1 when a
 * handler is set up in p->ctx (the interrupted context is in p->sig_ctx,
 * restored by the sigreturn call), -1 when the default action ends the
 * process (the number is in killed_by). The caller has switched to p's
 * page table. A handler runs with every other signal blocked, so no
 * handler ever interrupts another; SIGKILL is still taken. */
static int signal_take(struct k_proc *p)
{
    uint32_t set = p->sig_pending & ~p->sig_mask;
    if (set == 0u) {
        return 0;
    }
    uint32_t sig = 1u;
    while ((set & sig_bit(sig)) == 0u) {
        sig++;
    }
    p->sig_pending &= ~sig_bit(sig);
    uint32_t action = p->sig_handler[sig];
    if (sig == K_SIG_KILL || action == K_SIG_DFL) {
        if (sig != K_SIG_CHLD) {
            p->killed_by = sig;
            return -1;
        }
        return 0;
    }
    /* The handler is a plain function: the number in r0, and its return
     * goes into the trampoline the program named, which makes the
     * sigreturn call. The registers it must keep (r4-r11) are the
     * interrupted context's, put back with that context. */
    p->sig_ctx = p->ctx;
    p->sig_saved_mask = p->sig_mask;
    p->sig_mask = ~(sig_bit(K_SIG_KILL));
    p->ctx.r0 = sig;
    p->ctx.lr_usr = p->sig_tramp;
    p->ctx.pc = action;
    return 1;
}

/* Alarms whose tick has come: SIGALRM to their owners. */
static void alarms_due(void)
{
    for (k_pid i = 1; i < K_MAX_PROCS; i++) {
        struct k_proc *p = &s_procs[i];
        if (p->state != K_PROC_FREE && p->state != K_PROC_ZOMBIE && p->alarm_tick != 0u &&
            (int32_t)(s_ticks_total - p->alarm_tick) >= 0) {
            p->alarm_tick = 0u;
            k_proc_signal(i, K_SIG_ALRM);
        }
    }
}

/* Ticks until the nearest alarm (0: none). The idle loop asks, since an
 * alarm is a deadline the sleeping processes do not carry. */
static uint32_t alarm_next(void)
{
    uint32_t best = 0u;
    for (k_pid i = 1; i < K_MAX_PROCS; i++) {
        struct k_proc *p = &s_procs[i];
        if (p->state != K_PROC_FREE && p->state != K_PROC_ZOMBIE && p->alarm_tick != 0u) {
            uint32_t left = p->alarm_tick - s_ticks_total;
            if (best == 0u || left < best) {
                best = left;
            }
        }
    }
    return best;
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
static void suspend_current(void) __attribute__((noreturn));

void k_proc_block(void)
{
    k_proc_block_until(0u);
}

/* Blocks the calling process until k_proc_wake, or, with a tick other
 * than 0, until that tick passes (k_proc_tick): the restarted call then
 * finds k_proc_timed_out true. Never returns. */
void k_proc_block_until(uint32_t tick)
{
    struct k_proc *cur = proc_slot(s_current);
    if (!cur) {
        hal_panic("k_proc: block outside k_proc_run");
    }
    cur->waiting = K_PID_NONE;
    cur->wake_tick = tick;
    /* futex_va stays as the caller set it (the futex wait handler) or 0:
     * k_proc_wake clears it, and every other caller blocks on a pipe. */
    cur->restart = true;
    cur->state = K_PROC_BLOCKED;
    suspend_current();
}

/* Whether the running process was woken out of a call with a time limit
 * by the tick; the flag is the call's to take once. */
bool k_proc_timed_out(void)
{
    struct k_proc *cur = proc_slot(s_current);
    if (cur != NULL && cur->call_timed_out) {
        cur->call_timed_out = false;
        return true;
    }
    return false;
}

static void suspend_current(void)
{
    struct k_proc *cur = proc_slot(s_current);
    hal_user_ctx_save(&cur->ctx);
    hal_user_resume(HAL_USER_SUSPENDED, 0);
}

void k_proc_wake(k_pid pid)
{
    struct k_proc *p = proc_slot(pid);
    if (p && p->state == K_PROC_BLOCKED && p->restart) {
        p->restart = false;
        p->futex_va = 0u;
        p->wake_tick = 0u;   /* woken by what it waited for: the time limit is off */
        /* The saved pc is after the trap instruction: back it up, and
         * the resumed program makes the call again. */
        hal_user_ctx_restart(&p->ctx);
        p->state = K_PROC_RUNNING;
    }
}

/* Copy on write (see fork) for one page the current process maps, which
 * it is about to write: a write to a page more than one table maps. A
 * new page holds the copy for the writer, the shared one loses a table.
 * One table left (the other side copied first): the page is the
 * writer's own, made writable where it is. False when the page is not
 * the process's to write (not mapped, or not from the arena). */
/* ---------------------------------------------------------- files in memory */

/* The mapping of the space that holds the page at `va`, NULL for none. */
static struct k_fmap *fmap_at(struct k_space *space, uint32_t va)
{
    for (unsigned i = 0u; i < K_SPACE_FMAPS; i++) {
        struct k_fmap *m = &space->fmaps[i];
        if (m->used && va >= m->start && va < m->start + m->pages * K_PAGE) {
            return m;
        }
    }
    return NULL;
}

/* How many bytes of the file page `i` of the mapping holds: a page,
 * less at the end of the file (the file's size when it was mapped), 0
 * past it (the page reads as zero and is not written back). */
static uint32_t fmap_bytes(const struct k_fmap *m, uint32_t i)
{
    uint32_t pos = m->offset + i * K_PAGE;
    if (pos >= m->file.size) {
        return 0u;
    }
    uint32_t left = m->file.size - pos;
    return (left < K_PAGE) ? left : K_PAGE;
}

/* Maps page `i` of the mapping: the page the cache holds for that page of
 * the file, read in on a miss (k_cache.h), so a descriptor's write and a
 * mapping's read are one page. Writable for a shared mapping (the write
 * goes back to the file at munmap), read-only for a private one (the
 * write fault then copies it, as a page of a fork is copied). False when
 * the page is already mapped or the file does not answer. */
static bool fmap_fill(struct k_proc *cur, struct k_fmap *m, uint32_t i)
{
    uint32_t va = m->start + i * K_PAGE;
    uintptr_t pa;
    bool writable;
    if (hal_mmu_user_page(cur->space->table, va, &pa, &writable)) {
        return false;
    }
    uint32_t page = k_cache_page(&m->file, i + m->offset / K_PAGE);
    if (page == 0u) {
        /* Out of the cache: a page of the mapping's own, read directly. */
        page = k_page_alloc();
        uint32_t n = fmap_bytes(m, i);
        if (n != 0u && m->file.read(&m->file, m->offset + i * K_PAGE, k_page_kernel_va(page), n) < 0) {
            (void)k_page_release(page);
            return false;
        }
    }
    hal_mmu_user_map(cur->space->table, va, page, K_PAGE);
    hal_mmu_user_protect(cur->space->table, va, K_PAGE, m->shared);
    hal_mmu_tlb_flush();
    k_printf("[unix  ] proc %" PRIu32 " (%s): page %" PRIu32 " of the file at %#" PRIx32 "\n",
             (uint32_t)s_current, cur->name, i, va);
    return true;
}

/* Writes every page of a shared mapping that is mapped back to the
 * file, page by page (what the file had at the end of the mapping is
 * not made longer); returns how many pages went back. */
static uint32_t fmap_writeback(struct k_space *space, struct k_fmap *m)
{
    uint32_t pages = 0u;
    if (!m->shared) {
        return 0u;
    }
    for (uint32_t i = 0u; i < m->pages; i++) {
        uintptr_t pa;
        bool writable;
        uint32_t n = fmap_bytes(m, i);
        if (n != 0u && hal_mmu_user_page(space->table, m->start + i * K_PAGE, &pa, &writable)) {
            (void)m->file.write(&m->file, m->offset + i * K_PAGE, k_page_kernel_va((uint32_t)pa), n);
            pages++;
        }
    }
    return pages;
}

/* Gives every mapping of the space back: the shared pages are written
 * to their files, the records are cleared (the pages go with the table).
 * Called when the table is released: exec, and the last exit. */
static void fmaps_release(struct k_space *space)
{
    for (unsigned i = 0u; i < K_SPACE_FMAPS; i++) {
        if (space->fmaps[i].used) {
            fmap_writeback(space, &space->fmaps[i]);
            space->fmaps[i].used = false;
        }
    }
}

/* munmap: the pages in [va, va + len) are unmapped and given back; a
 * file mapping that starts at va is written back first and forgotten.
 * 0, or -1 when nothing is mapped at va. */
static int space_unmap(struct k_space *space, uint32_t va, uint32_t len)
{
    if (len == 0u) {
        return -1;
    }
    bool any = false;
    for (unsigned i = 0u; i < K_SPACE_FMAPS; i++) {
        struct k_fmap *m = &space->fmaps[i];
        if (m->used && m->start == va) {
            uint32_t back = fmap_writeback(space, m);
            k_printf("[unix  ] proc %" PRIu32 " (%s): unmapped %s, %" PRIu32 " pages written back\n",
                     (uint32_t)s_current, proc_slot(s_current)->name, m->file.name, back);
            m->used = false;
            any = true;
        }
    }
    uint32_t end = va + len;
    for (uint32_t page = va & ~(K_PAGE - 1u); page < end && page >= va; page += K_PAGE) {
        uintptr_t pa;
        bool writable;
        if (hal_mmu_user_page(space->table, page, &pa, &writable)) {
            (void)k_page_release((uint32_t)pa);
            any = true;
        }
        hal_mmu_user_unmap(space->table, page, K_PAGE);
    }
    hal_mmu_tlb_flush();
    return any ? 0 : -1;
}

/* Copy on write (see fork) for one page the current process maps, which
 * it is about to write: a write to a page more than one table maps. A
 * new page holds the copy for the writer, the shared one loses a table.
 * One table left (the other side copied first): the page is the
 * writer's own, made writable where it is. False when the page is not
 * the process's to write (not mapped, or not from the arena). */
static bool cow_page(struct k_proc *cur, uint32_t va)
{
    uintptr_t pa;
    bool writable;
    if (!hal_mmu_user_page(cur->space->table, va, &pa, &writable)) {
        return false;
    }
    if (writable) {
        return true;
    }
    if (!k_page_in_arena(pa)) {
        return false;
    }
    uint32_t refs = k_page_refs(pa);
    if (refs == 1u) {
        /* Only this table maps the page now: the other side copied and
         * let it go, leaving this entry read-only. The page is the
         * writer's own; nothing to copy, the entry is made writable. */
        hal_mmu_user_protect(cur->space->table, va, HAL_MMU_PAGE, true);
        hal_mmu_tlb_flush();
        return true;
    }
    if (refs == 0u) {
        return false;
    }
    /* Two tables or more: the writer gets a page of its own with the
     * bytes, and the shared page loses this table. */
    uint32_t own = k_page_alloc();
    memcpy(kernel_va(own), kernel_va((uint32_t)pa), K_PAGE);
    k_page_release((uint32_t)pa);
    hal_mmu_user_map(cur->space->table, va, own, HAL_MMU_PAGE);
    hal_mmu_tlb_flush();
    k_printf("[unix  ] proc %" PRIu32 " (%s): copy on write at %#" PRIx32 "\n", (uint32_t)s_current,
             cur->name, va);
    return true;
}

/* The kernel writes the program's memory for it (k_user_out, after a
 * read): the write is the program's, so a page shared since a fork is
 * copied first, as the program's own write would have been. Without
 * this the kernel's write would land in the page the other process
 * reads (or fault, where the table keeps the kernel out too). */
void k_proc_user_writable(uint32_t va, uint32_t n)
{
    struct k_proc *cur = proc_slot(s_current);
    if (!cur || n == 0u || va >= 0x80000000u) {
        return;
    }
    uint32_t page = va & ~(K_PAGE - 1u);
    uint32_t last = (va + n - 1u) & ~(K_PAGE - 1u);
    for (; page <= last; page += K_PAGE) {
        (void)cow_page(cur, page);
    }
}

/* A fault of the program: a page of a mapped file that was not touched
 * yet is read in (a read fault, or the write of a private mapping, which
 * is then copied as below); a write to a page another table maps is
 * copy on write; the instruction is retried. */
bool hal_user_fault(uint32_t far, bool write)
{
    struct k_proc *cur = proc_slot(s_current);
    if (!cur || far >= 0x80000000u) {
        return false;
    }
    uint32_t page = far & ~(HAL_MMU_PAGE - 1u);
    struct k_fmap *m = fmap_at(cur->space, page);
    if (m != NULL) {
        uintptr_t pa;
        bool writable;
        if (!hal_mmu_user_page(cur->space->table, page, &pa, &writable) &&
            fmap_fill(cur, m, (page - m->start) / K_PAGE)) {
            return true;
        }
    }
    if (!write) {
        return false;
    }
    return cow_page(cur, page);
}

/* fork, wait, yield --------------------------------------------------------- */

bool k_proc_syscall(uint32_t nr, uint32_t a0, uint32_t a1, uint32_t a2, uint32_t *result)
{
    bool ok = syscall_handle(nr, a0, a1, a2, result);
    if (ok) {
        /* The result is known here (the caller's own calls, if any, go
         * through k_proc_call_result when they answer): the thread's
         * errno is written before a signal is delivered over the return,
         * so the program sees both. */
        k_proc_call_result((int32_t)*result);
    }
    struct k_proc *cur = proc_slot(s_current);
    if (ok && cur && cur->state == K_PROC_RUNNING && (cur->sig_pending & ~cur->sig_mask) != 0u) {
        /* A signal is pending and the call is about to return: the kernel
         * delivers it first instead of returning. The registers are
         * the call's return (the result in r0, the pc after the trap),
         * and that is the context the handler interrupts; sigreturn
         * brings the program back here, with the result. */
        hal_user_ctx_save(&cur->ctx);
        cur->ctx.r0 = *result;
        hal_user_resume(HAL_USER_SUSPENDED, 0);
    }
    return ok;
}

static bool syscall_handle(uint32_t nr, uint32_t a0, uint32_t a1, uint32_t a2, uint32_t *result)
{
    struct k_proc *cur = proc_slot(s_current);
    switch (nr) {
    case K_SYS_KILL: {
        k_pid pid = a0;
        uint32_t sig = a1;
        if (!sig_valid(sig)) {
            k_errno_set(EINVAL);
            *result = (uint32_t)-1;
            return true;
        }
        if (pid == 0u) {
            /* Every process but the caller, as kill(0, sig) does. */
            for (k_pid i = 1; i < K_MAX_PROCS; i++) {
                if (i != s_current) {
                    k_proc_signal(i, sig);
                }
            }
        } else {
            struct k_proc *p = proc_slot(pid);
            if (!p || p->state == K_PROC_FREE || p->state == K_PROC_ZOMBIE) {
                k_errno_set(ESRCH);
                *result = (uint32_t)-1;
                return true;
            }
            k_proc_signal(pid, sig);
        }
        *result = 0;
        return true;
    }
    case K_SYS_SIGACTION: {
        uint32_t sig = a0;
        if (!sig_valid(sig) || sig == K_SIG_KILL || (a1 != K_SIG_DFL && a1 != K_SIG_IGN && a2 == 0u)) {
            k_errno_set(EINVAL);
            *result = (uint32_t)-1;
            return true;
        }
        if (cur) {
            cur->sig_handler[sig] = a1;
            cur->sig_tramp = a2;
        }
        *result = 0;
        return true;
    }
    case K_SYS_SIGRETURN:
        /* The handler returned into the trampoline, which called this:
         * the interrupted context is the context again, and the blocked
         * set is the one from before the handler. */
        if (cur) {
            cur->ctx = cur->sig_ctx;
            cur->sig_mask = cur->sig_saved_mask;
            hal_user_resume(HAL_USER_SUSPENDED, 0);
        }
        *result = 0;
        return true;
    case K_SYS_SIGPROCMASK: {
        uint32_t old = cur ? cur->sig_mask : 0u;
        uint32_t set = a1 & ~sig_bit(K_SIG_KILL);
        if (cur) {
            if (a0 == 0u) {
                cur->sig_mask = set;
            } else if (a0 == 1u) {
                cur->sig_mask |= set;
            } else {
                cur->sig_mask &= ~set;
            }
        }
        *result = old;
        return true;
    }
    case K_SYS_ALARM: {
        uint32_t old = 0u;
        if (cur) {
            int32_t left = (int32_t)(cur->alarm_tick - s_ticks_total);
            if (cur->alarm_tick != 0u && left > 0) {
                old = ((uint32_t)left + K_PROC_TICKS_PER_SECOND - 1u) / K_PROC_TICKS_PER_SECOND;
            }
            cur->alarm_tick = a0 != 0u ? s_ticks_total + a0 * K_PROC_TICKS_PER_SECOND : 0u;
        }
        *result = old;
        return true;
    }
    case K_SYS_MKDIR:
    case K_SYS_CHDIR:
    case K_SYS_UNLINK:
    case K_SYS_RMDIR: {
        char path[K_VFS_PATH_MAX + 1u];
        if (!cur || !k_user_str(path, a0, sizeof(path))) {
            k_errno_set(EFAULT);
            *result = (uint32_t)-1;
            return true;
        }
        int rc;
        if (nr == K_SYS_CHDIR) {
            char dir[K_VFS_PATH_MAX + 1u];
            rc = k_file_chdir(path, cur->cwd, dir);
            if (rc == 0) {
                strcpy(cur->cwd, dir);
                k_printf("[unix  ] proc %" PRIu32 ": chdir %s\n", (uint32_t)s_current, dir);
            }
        } else if (nr == K_SYS_MKDIR) {
            rc = k_file_mkdir(path, cur->cwd);
        } else {
            rc = k_file_unlink(path, cur->cwd, nr == K_SYS_RMDIR);
        }
        *result = (rc == 0) ? 0u : (uint32_t)-1;
        return true;
    }
    case K_SYS_RENAME:
    case K_SYS_LINK: {
        char path[K_VFS_PATH_MAX + 1u];
        char path2[K_VFS_PATH_MAX + 1u];
        if (!cur || !k_user_str(path, a0, sizeof(path)) || !k_user_str(path2, a1, sizeof(path2))) {
            k_errno_set(EFAULT);
            *result = (uint32_t)-1;
            return true;
        }
        int rc = (nr == K_SYS_RENAME) ? k_file_rename(path, path2, cur->cwd)
                                      : k_file_link(path, path2, cur->cwd);
        *result = (rc == 0) ? 0u : (uint32_t)-1;
        return true;
    }
    case K_SYS_STAT:
    case K_SYS_LSTAT: {
        char path[K_VFS_PATH_MAX + 1u];
        if (!cur || !k_user_str(path, a0, sizeof(path))) {
            *result = (uint32_t)-1;
            return true;
        }
        uint32_t words[2] = {0u, 0u};
        int rc = (nr == K_SYS_STAT) ? k_file_stat(path, cur->cwd, &words[0], &words[1])
                                    : k_file_stat_link(path, cur->cwd, &words[0], &words[1]);
        if (rc == 0) {
            k_user_out(a1, (const uint8_t *)words, sizeof(words));
        }
        *result = (rc == 0) ? 0u : (uint32_t)-1;
        return true;
    }
    case K_SYS_SYMLINK: {
        char target[K_VFS_PATH_MAX + 1u];
        char path[K_VFS_PATH_MAX + 1u];
        if (!cur || !k_user_str(target, a0, sizeof(target)) || !k_user_str(path, a1, sizeof(path))) {
            k_errno_set(EFAULT);
            *result = (uint32_t)-1;
            return true;
        }
        int rc = k_file_symlink(target, path, cur->cwd);
        *result = (rc == 0) ? 0u : (uint32_t)-1;
        return true;
    }
    case K_SYS_READLINK: {
        char path[K_VFS_PATH_MAX + 1u];
        char buf[K_VFS_PATH_MAX + 1u];
        if (!cur || !k_user_str(path, a0, sizeof(path))) {
            k_errno_set(EFAULT);
            *result = (uint32_t)-1;
            return true;
        }
        uint32_t n = a2 > sizeof(buf) ? sizeof(buf) : a2;
        int len = k_file_readlink(path, cur->cwd, buf, n);
        if (len > 0) {
            k_user_out(a1, (const uint8_t *)buf, (uint32_t)len);
        }
        *result = (len < 0) ? (uint32_t)-1 : (uint32_t)len;
        return true;
    }
    case K_SYS_MOUNT:
    case K_SYS_UMOUNT: {
        char path[K_VFS_PATH_MAX + 1u];
        char path2[K_VFS_PATH_MAX + 1u];
        if (!cur || !k_user_str(path, a0, sizeof(path)) ||
            (nr == K_SYS_MOUNT && !k_user_str(path2, a1, sizeof(path2)))) {
            k_errno_set(EFAULT);
            *result = (uint32_t)-1;
            return true;
        }
        int rc = (nr == K_SYS_MOUNT) ? k_file_mount(path, path2, cur->cwd)
                                     : k_file_umount(path, cur->cwd);
        *result = (rc == 0) ? 0u : (uint32_t)-1;
        return true;
    }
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
    /* The clock: milliseconds since boot (hal_millis, which the tickless
     * idle keeps whole). The board has no time of day, so every clock is
     * the same one. */
    case K_SYS_GETTIMEOFDAY: {
        uint32_t ms = hal_millis();
        uint32_t tv[2] = {ms / 1000u, (ms % 1000u) * 1000u};
        if (a0 != 0u) {
            k_user_out(a0, (const uint8_t *)tv, sizeof(tv));
        }
        *result = 0;
        return true;
    }
    case K_SYS_CLOCK_GETTIME: {
        if (a0 > 1u) {
            k_errno_set(EINVAL);
            *result = (uint32_t)-1;
            return true;
        }
        uint32_t ms = hal_millis();
        uint32_t ts[2] = {ms / 1000u, (ms % 1000u) * 1000000u};
        if (a1 != 0u) {
            k_user_out(a1, (const uint8_t *)ts, sizeof(ts));
        }
        *result = 0;
        return true;
    }
    case K_SYS_NANOSLEEP: {
        uint32_t req[2] = {0u, 0u};
        if (!cur || a0 == 0u) {
            k_errno_set(EFAULT);
            *result = (uint32_t)-1;
            return true;
        }
        k_user_in((uint8_t *)req, a0, sizeof(req));
        uint32_t ms = req[0] * 1000u + req[1] / 1000000u;
        if (ms == 0u) {
            *result = 0;
            return true;
        }
        /* Sleeps to the next tick, then asks the clock again: the call is
         * made again (k_proc_block_until) and ends when the reading is
         * past the target, so the sleep is the request rounded up to a
         * tick boundary, at most a tick more. */
        bool timed_out = k_proc_timed_out();
        if (timed_out && (int32_t)(hal_millis() - cur->sleep_until_ms) >= 0) {
            if (a1 != 0u) {
                uint32_t rem[2] = {0u, 0u};
                (void)k_user_out(a1, (const uint8_t *)rem, sizeof(rem));
            }
            *result = 0;
            return true;
        }
        if (!timed_out) {
            cur->sleep_until_ms = hal_millis() + ms;
        }
        k_proc_block_until(k_proc_ticks() + 1u);
        return true;
    }
    case K_SYS_WAIT: {
        k_pid pid = a0;
        struct k_proc *child = proc_slot(pid);
        /* FREE too: a slot reaped as its thread ended (detached) still
         * carries the parent it had. */
        if (!child || child->state == K_PROC_FREE || child->parent != s_current) {
            k_errno_set(ECHILD);
            *result = (uint32_t)-1;
            return true;
        }
        if (child->state != K_PROC_ZOMBIE) {
            /* Nothing to collect yet: the parent sleeps until the child
             * exits, and the scheduler's loop wakes it with the code in
             * r0 and reaps the child there (k_proc_run); the lines below
             * run only for a child that has exited already. */
            cur->waiting = pid;
            cur->state = K_PROC_BLOCKED;
            suspend_current();
        }
        *result = child->exit_code;
        k_proc_reap(pid);
        return true;
    }
    case K_SYS_SLEEP: {
        /* Asleep for a0 ticks: BLOCKED with nothing to wait for but the
         * tick (k_proc_tick wakes it); sleep's result is 0. */
        if (cur && a0 != 0u) {
            cur->waiting = K_PID_NONE;
            cur->wake_tick = s_ticks_total + a0;
            cur->state = K_PROC_BLOCKED;
            suspend_current();
        }
        *result = 0;
        return true;
    }
    case K_SYS_WAITPID: {
        /* The child a0, or any child of the caller (K_PID_ANY): the
         * first zombie one answers at once; otherwise the caller blocks
         * with K_PID_ANY in waiting and the exit path (k_proc_run) picks
         * the child that ended. */
        bool any = a0 == K_PID_ANY;
        bool nohang = a2 != 0u;   /* WNOHANG: 0 when no child has ended, never block */
        k_pid pid = any ? K_PID_NONE : a0;
        bool has_child = false;
        if (any) {
            for (k_pid i = 1; i < K_MAX_PROCS; i++) {
                if (s_procs[i].state != K_PROC_FREE && s_procs[i].parent == s_current) {
                    has_child = true;
                    if (s_procs[i].state == K_PROC_ZOMBIE) {
                        pid = i;
                        break;
                    }
                }
            }
        }
        if (any && !has_child) {
            k_errno_set(ECHILD);
            *result = (uint32_t)-1;   /* nothing to wait for */
            return true;
        }
        if (nohang) {
            /* No blocking: a zombie (pid found above, or the one named) or 0. */
            struct k_proc *z = proc_slot(pid);
            *result = (pid != K_PID_NONE && z != NULL && z->state == K_PROC_ZOMBIE) ? pid : 0u;
            if (*result != 0u && a1 != 0u) {
                k_user_out(a1, (const uint8_t *)&z->exit_code, sizeof(z->exit_code));
            }
            if (*result != 0u) {
                k_proc_reap(pid);
            }
            return true;
        }
        if (pid == K_PID_NONE) {
            /* Any child, and none has ended: wait for the next one. */
            cur->waiting = K_PID_ANY;
            cur->wait_status = a1;
            cur->state = K_PROC_BLOCKED;
            suspend_current();
        }
        struct k_proc *child = proc_slot(pid);
        /* FREE too: the slot of a thread reaped as it ended (detached),
         * which still carries the parent it had. */
        if (!child || child->state == K_PROC_FREE || child->parent != s_current) {
            k_errno_set(ECHILD);
            *result = (uint32_t)-1;
            return true;
        }
        if (child->state != K_PROC_ZOMBIE) {
            /* Nothing to collect yet: the caller blocks. The exit path
             * in k_proc_run wakes it: wait() gets the code in r0 and
             * the child reaped there; a waitpid that asked for the
             * code to be written to its memory makes its call again
             * (restart, as a pipe wake does), so the write goes through
             * its own tables and copy on write, and the lines below do
             * it with the zombie the exit path left. */
            cur->waiting = any ? K_PID_ANY : pid;
            cur->wait_status = a1;
            cur->state = K_PROC_BLOCKED;
            suspend_current();
        }
        /* Here the child is a zombie: the code goes where asked, the
         * pid is the answer. */
        if (a1 != 0u) {
            k_user_out(a1, (const uint8_t *)&child->exit_code, sizeof(child->exit_code));
        }
        *result = (uint32_t)pid;
        k_proc_reap(pid);
        return true;
    }
    case K_SYS_SBRK: {
        int32_t delta = (int32_t)a0;
        *result = cur ? (uint32_t)k_proc_sbrk(delta) : (uint32_t)-1;
        return true;
    }
    case K_SYS_MMAP: {
        /* Anonymous memory: a0 bytes, rounded up to pages, zeroed, at
         * the space's next free address; 0 when the length is 0. */
        uint32_t pages = (a0 + K_PAGE - 1u) / K_PAGE;
        *result = (cur && pages != 0u) ? k_proc_space_map(cur->space, pages) : 0u;
        return true;
    }
    case K_SYS_MMAPFILE: {
        /* A file in memory: the descriptor's vnode is copied into a
         * record of the space, the pages are mapped when touched. */
        *result = (uint32_t)-1;
        if (!cur || a1 == 0u || (a2 & (K_PAGE - 1u)) != 0u) {
            k_errno_set(EINVAL);
            return true;
        }
        k_vnode file;
        if (!k_file_vnode(s_current, (int)a0, &file) || file.kind != K_VNODE_FILE ||
            file.read == NULL || file.stream) {
            return true;
        }
        struct k_space *space = cur->space;
        struct k_fmap *m = NULL;
        for (unsigned i = 0u; i < K_SPACE_FMAPS; i++) {
            if (!space->fmaps[i].used) {
                m = &space->fmaps[i];
                break;
            }
        }
        uint32_t pages = (a1 + K_PAGE - 1u) / K_PAGE;
        if (m == NULL || pages == 0u) {
            return true;
        }
        m->file = file;
        /* The range is reserved, not mapped: a page is read from the
         * file and mapped at its first touch (hal_user_fault). */
        m->start = space->mmap_next;
        space->mmap_next += pages * K_PAGE;
        m->pages = pages;
        m->offset = a2 & 0x7fffffffu;
        m->shared = (a2 & 0x80000000u) != 0u;
        m->used = true;
        k_printf("[unix  ] proc %" PRIu32 " (%s): maps %" PRIu32 " pages of %s at %#" PRIx32 "%s\n",
                 (uint32_t)s_current, cur->name, pages, file.name, m->start,
                 m->shared ? ", shared" : ", private");
        *result = m->start;
        return true;
    }
    case K_SYS_MUNMAP:
        *result = (uint32_t)space_unmap(cur->space, a0, a1);
        return true;
    case K_SYS_FUTEX_WAIT: {
        /* The program asks to sleep until a futex wake of this address,
         * unless the word at the address is no longer a1 (then -1 at
         * once, as the value it saw is gone). A wait that was chosen by a
         * wake makes its call again (k_proc_wake) and answers 0 here,
         * without looking at the word: what it waited for has happened. */
        *result = (uint32_t)-1;
        if (!cur || (a0 & 3u) != 0u || a0 >= 0x80000000u) {
            k_errno_set(EINVAL);
            return true;
        }
        if (cur->futex_woken) {
            cur->futex_woken = false;
            *result = 0u;
            return true;
        }
        uint32_t word = 0u;
        k_user_in((uint8_t *)&word, a0, sizeof(word));
        if (word != a1) {
            return true;
        }
        cur->futex_va = a0;
        k_proc_block();
    }
    case K_SYS_FUTEX_WAKE: {
        /* Wakes up to a1 processes blocked in a futex wait on this
         * address in the caller's address space (another space has
         * another page at that address); returns how many. */
        uint32_t woken = 0u;
        for (k_pid i = 1; i < K_MAX_PROCS && woken < a1; i++) {
            struct k_proc *p = &s_procs[i];
            if (p->state == K_PROC_BLOCKED && p->restart && p->futex_va == a0 &&
                (cur == NULL || p->space == cur->space)) {
                p->futex_woken = true;
                k_proc_wake(i);
                woken++;
            }
        }
        if (woken != 0u) {
            k_printf("[unix  ] proc %" PRIu32 " (%s): futex wake at %#" PRIx32 ": %" PRIu32 " woken\n",
                     (uint32_t)s_current, cur ? cur->name : "?", a0, woken);
        }
        *result = woken;
        return true;
    }
    case K_SYS_THREAD: {
        /* A thread: a process in the caller's address space (the same
         * table, so the same memory), with a stack of its own mapped at
         * the space's next thread-stack address, started at a0 with a1
         * and a2 in r0 and r1. It is scheduled like any process, its
         * parent is the caller (wait collects it), and the pages are
         * the space's, given back when the last process in the space
         * exits. */
        if (!cur) {
            hal_panic("k_proc: thread outside k_proc_run");
        }
        k_pid pid = proc_slot_free();
        if (pid == K_PID_NONE) {
            k_errno_set(EAGAIN);
            *result = (uint32_t)-1;
            return true;
        }
        struct k_proc *t = &s_procs[pid];
        struct k_space *space = cur->space;
        /* A block of its own under its stack (k_proc.h); the block is
         * the first page, the stack the ones after it. */
        uint32_t stack = space->stack_next;
        uint32_t tls = stack;
        for (uint32_t i = 0; i < K_PROC_THREAD_STACK_PAGES + 1u; i++) {
            hal_mmu_user_map(space->table, stack + i * K_PAGE, k_page_alloc(), K_PAGE);
        }
        space->stack_next += (K_PROC_THREAD_STACK_PAGES + 1u) * K_PAGE;
        space->refs++;
        t->space = space;
        t->thread_stack = stack;
        t->tls = tls;
        t->name = cur->name;
        t->state = K_PROC_RUNNING;
        t->parent = s_current;
        t->waiting = K_PID_NONE;
        t->wake_tick = 0u;
        t->restart = false;
        t->wait_status = 0u;
        t->arg = a1;
        t->exit_code = 0u;
        t->faulted = false;
        t->futex_va = 0u;
        t->futex_woken = false;
        t->call_timed_out = false;
        t->detached = false;
        sig_reset(t);
        ctx_thread(&t->ctx, a0, a1, a2, stack + (K_PROC_THREAD_STACK_PAGES + 1u) * K_PAGE, tls);
        /* The table the CPU uses changed: the stack is mapped in it. */
        hal_mmu_tlb_flush();
        /* Threads share the open files, as fork does (a copy of the
         * descriptors, each shared). */
        k_file_fork(s_current, pid);
        k_printf("[unix  ] proc %" PRIu32 " (%s): thread %" PRIu32 " at %#" PRIx32 "\n",
                 (uint32_t)s_current, cur->name, (uint32_t)pid, a0);
        *result = pid;
        return true;
    }
    case K_SYS_DETACH: {
        /* The thread a0 is detached: reaped as it ends, so wait never
         * finds it. Only a thread of the caller's own space (the caller
         * may be the thread itself: pthread_detach(pthread_self())). */
        struct k_proc *t = (a0 < K_MAX_PROCS) ? &s_procs[a0] : NULL;
        if (!cur || t == NULL || t->state == K_PROC_FREE || t->space != cur->space) {
            k_errno_set(ESRCH);
            *result = (uint32_t)-1;
            return true;
        }
        if (t->thread_stack == 0u) {
            k_errno_set(EINVAL);
            *result = (uint32_t)-1;
            return true;
        }
        t->detached = true;
        *result = 0u;
        return true;
    }
    case K_SYS_FORK: {
        if (!cur) {
            hal_panic("k_proc: fork outside k_proc_run");
        }
        k_pid pid = proc_slot_free();
        if (pid == K_PID_NONE) {
            k_errno_set(EAGAIN);   /* the process table is full */
            *result = (uint32_t)-1;
            return true;
        }
        struct k_proc *child = &s_procs[pid];
        child->space = space_alloc();
        memset(child->space->table, 0, sizeof(child->space->table));
        /* Copy on write: the child maps the parent's pages, the same
         * physical memory, and both tables mark them read-only in user
         * mode. The first write from either side faults (hal_user_fault,
         * above) and only that page is copied. The text, which nobody
         * writes, is never copied at all. */
        uintptr_t va = 0u, pa;
        bool writable;
        while (hal_mmu_user_next_page(cur->space->table, &va, &pa, &writable)) {
            hal_mmu_user_map(child->space->table, va, pa, HAL_MMU_PAGE);
            hal_mmu_user_protect(child->space->table, va, HAL_MMU_PAGE, false);
            if (writable) {
                hal_mmu_user_protect(cur->space->table, va, HAL_MMU_PAGE, false);
            }
            k_page_share((uint32_t)pa);
            va += HAL_MMU_PAGE;
        }
        /* The parent's table is the one the CPU uses: it changed. */
        hal_mmu_tlb_flush();
        child->name = cur->name;
        child->state = K_PROC_RUNNING;
        child->parent = s_current;
        child->waiting = K_PID_NONE;
        child->restart = false;
        child->wait_status = 0u;
        child->arg = cur->arg;
        child->exit_code = 0;
        child->faulted = false;
        child->tls = cur->tls;   /* the same block address, in a table of its own: r9 keeps pointing at it */
        child->futex_va = 0u;
        child->futex_woken = false;
        child->call_timed_out = false;
        /* The space's bookkeeping is the parent's: the break, where the
         * next mapping and thread stack go, and the files mapped into
         * the space. A shared mapping is mapped in both as every page
         * of a fork is, read-only: the child's writes to it are copies
         * (a shared mapping is private after a fork). */
        child->space->brk = cur->space->brk;
        child->space->brk_end = cur->space->brk_end;
        child->space->mmap_next = cur->space->mmap_next;
        child->space->stack_next = cur->space->stack_next;
        memcpy(child->space->fmaps, cur->space->fmaps, sizeof(child->space->fmaps));
        /* Signals: the child inherits the actions and the blocked set,
         * and starts with nothing pending and no alarm of its own. */
        sig_reset(child);
        memcpy(child->sig_handler, cur->sig_handler, sizeof(child->sig_handler));
        child->sig_mask = cur->sig_mask;
        child->sig_tramp = cur->sig_tramp;
        strcpy(child->cwd, cur->cwd);   /* the working directory is inherited */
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

const char *k_proc_cwd(k_pid pid)
{
    struct k_proc *p = proc_slot(pid);
    return (p != NULL) ? p->cwd : "/";
}

void k_proc_set_cwd(const char *cwd)
{
    struct k_proc *p = proc_slot(s_current);
    if (p != NULL) {
        strcpy(p->cwd, cwd);
    }
}

void k_proc_reap(k_pid pid)
{
    struct k_proc *p = proc_slot(pid);
    if (!p || p->state != K_PROC_ZOMBIE) {
        return;
    }
    k_printf("[unix  ] proc %" PRIu32 " reaped\n", (uint32_t)pid);
    if (p->thread_stack != 0u) {
        /* A thread: its block and its stack are its own. The space stays
         * for the processes still in it. */
        for (uint32_t i = 0; i < K_PROC_THREAD_STACK_PAGES + 1u; i++) {
            uintptr_t va = p->thread_stack + i * K_PAGE, pa;
            bool writable;
            if (hal_mmu_user_page(p->space->table, va, &pa, &writable)) {
                k_page_release((uint32_t)pa);
            }
            hal_mmu_user_unmap(p->space->table, va, K_PAGE);
        }
        /* The table may be the one the CPU uses (a sibling thread was
         * running): forget the mapping. */
        hal_mmu_tlb_flush();
        p->thread_stack = 0u;
        p->space->refs--;
    } else if (p->space->refs > 1u) {
        /* Others still run in the space (threads of a process that
         * exited first): the memory is theirs. */
        p->space->refs--;
    } else {
        fmaps_release(p->space);
        table_release(p->space->table);
        p->space->refs = 0u;
    }
    p->space = NULL;
    p->state = K_PROC_FREE;
    p->name = NULL;
}

int k_proc_exec(const char *path, uint32_t arg)
{
    struct k_proc *cur = proc_slot(s_current);
    k_vnode file;
    if (!cur || cur->thread_stack != 0u || !k_vfs_lookup(path, cur->cwd, &file) ||
        file.kind != K_VNODE_FILE || !is_program(&file)) {
        /* A thread does not exec: its image is not its own to replace. */
        k_errno_set(cur && cur->thread_stack != 0u ? EPERM : ENOENT);
        return -1;
    }
    /* The old image is gone only once the new one is known to be an ELF:
     * a failed exec leaves the calling program running, as in Unix. */
    fmaps_release(cur->space);
    table_release(cur->space->table);
    uint32_t entry = 0u;
    if (!proc_load(cur, &file, &entry)) {
        hal_panic("k_proc: exec %s: the ELF checked but did not load", path);
    }
    cur->name = file.name;
    sig_exec(cur);
    cur->arg = arg;
    ctx_start(&cur->ctx, entry, arg, 0u, K_PROC_STACK_TOP);
    k_printf("[unix  ] proc %" PRIu32 " (%s): exec %" PRIu32 " bytes from %s\n",
             (uint32_t)s_current, cur->name, file.size, path);
    /* The same process, a new program: back to the scheduler's loop,
     * which runs it on the table just written, from its first
     * instruction. */
    hal_user_resume(HAL_USER_SUSPENDED, 0);
    __builtin_unreachable();
}

/* Copies the strings whose addresses the NULL-ended array at the user
 * address `from` holds into `out`, at most `max` of them (the rest are
 * left out, a longer one is cut, as Unix does); returns how many. The
 * addresses are read out of the old image, which is why this runs before
 * it is replaced. */
static uint32_t strings_in(uint32_t from, char out[][K_PROC_ARG_BYTES], uint32_t max)
{
    uint32_t n = 0u;
    if (from == 0u) {
        return 0u;
    }
    for (; n < max; n++) {
        uint32_t p = 0u;
        k_user_in((uint8_t *)&p, from + n * 4u, sizeof(p));
        if (p == 0u) {
            break;
        }
        if (!k_user_str(out[n], p, K_PROC_ARG_BYTES)) {
            out[n][K_PROC_ARG_BYTES - 1u] = '\0';
        }
    }
    return n;
}

/* Puts `n` strings on the top of the new stack (downward from *sp), then
 * the array of their addresses below them, NULL-ended and aligned, and
 * leaves *sp under the array. Returns the array's address. */
static uint32_t strings_on_stack(uint32_t *table, uint32_t *sp, char strings[][K_PROC_ARG_BYTES],
                                 uint32_t n, uint32_t *ptrs)
{
    for (uint32_t i = 0u; i < n; i++) {
        uint32_t len = (uint32_t)strlen(strings[i]) + 1u;
        *sp -= len;
        user_write(table, *sp, strings[i], len);
        ptrs[i] = *sp;
    }
    ptrs[n] = 0u;
    *sp = (*sp - (n + 1u) * 4u) & ~3u;
    user_write(table, *sp, ptrs, (n + 1u) * 4u);
    return *sp;
}

int k_proc_execve(const char *path, uint32_t argv, uint32_t envp)
{
    struct k_proc *cur = proc_slot(s_current);
    k_vnode file;
    if (!cur || cur->thread_stack != 0u || !k_vfs_lookup(path, cur->cwd, &file) ||
        file.kind != K_VNODE_FILE || !is_program(&file)) {
        return -1;
    }
    /* The arguments and the environment come out of the old image before
     * it is gone: the strings, in the kernel. */
    static char args[K_PROC_ARG_MAX][K_PROC_ARG_BYTES];
    static char envs[K_PROC_ENV_MAX][K_PROC_ARG_BYTES];
    static uint32_t argp[K_PROC_ARG_MAX + 1u];
    static uint32_t envp2[K_PROC_ENV_MAX + 1u];
    uint32_t argc = strings_in(argv, args, K_PROC_ARG_MAX);
    uint32_t envc = strings_in(envp, envs, K_PROC_ENV_MAX);
    /* Then the image is replaced as exec does. */
    fmaps_release(cur->space);
    table_release(cur->space->table);
    uint32_t entry = 0u;
    if (!proc_load(cur, &file, &entry)) {
        hal_panic("k_proc: exec %s: the ELF checked but did not load", path);
    }
    /* The strings go at the top of the new stack, the environment's under
     * the arguments', and each array of addresses below its strings; sp
     * ends under both. The program gets the count in r0, the arguments'
     * array in r1 and the environment's in r2, which is what a C
     * main(argc, argv, envp) reads. */
    uint32_t *table = cur->space->table;
    uint32_t sp = K_PROC_STACK_TOP;
    uint32_t envp_va = strings_on_stack(table, &sp, envs, envc, envp2);
    uint32_t argv_va = strings_on_stack(table, &sp, args, argc, argp);
    cur->name = file.name;
    sig_exec(cur);
    cur->arg = argc;
    ctx_start(&cur->ctx, entry, argc, argv_va, sp);
    cur->ctx.r2 = envp_va;
    k_printf("[unix  ] proc %" PRIu32 " (%s): exec %" PRIu32 " bytes from %s with %" PRIu32 " arguments\n",
             (uint32_t)s_current, cur->name, file.size, path, argc);
    hal_user_resume(HAL_USER_SUSPENDED, 0);
    __builtin_unreachable();
}

int32_t k_proc_sbrk(int32_t delta)
{
    struct k_proc *cur = proc_slot(s_current);
    if (!cur) {
        return -1;
    }
    struct k_space *space = cur->space;
    uint32_t old = space->brk;
    uint32_t want = (uint32_t)((int32_t)old + delta);
    if (delta > 0) {
        /* Map the pages the new break reaches into, whole pages, lazily:
         * a break in the middle of a page costs nothing more. */
        uint32_t end = (want + K_PAGE - 1u) & ~(K_PAGE - 1u);
        while (space->brk_end < end) {
            hal_mmu_user_map(space->table, space->brk_end, k_page_alloc(), K_PAGE);
            space->brk_end += K_PAGE;
        }
    } else {
        uint32_t end = (want + K_PAGE - 1u) & ~(K_PAGE - 1u);
        while (space->brk_end > end) {
            space->brk_end -= K_PAGE;
            uintptr_t pa;
            bool writable;
            if (hal_mmu_user_page(space->table, space->brk_end, &pa, &writable)) {
                k_page_release((uint32_t)pa);
            }
            hal_mmu_user_unmap(space->table, space->brk_end, K_PAGE);
        }
        hal_mmu_tlb_flush();
    }
    space->brk = want;
    return (int32_t)old;
}
