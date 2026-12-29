/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * Kernel threads for the unix profile: cooperative, round-robin, static.
 *
 * A thread is a function with a stack of its own. The scheduler owns an
 * array of them in creation order and a current index; k_thread_yield()
 * moves the index to the next runnable thread and asks the HAL to swap
 * stacks (hal_ctx_switch). Nothing pre-empts a thread here: a thread
 * runs until it yields, exits, or runs a user program (which, from the
 * kernel's side, is a call that returns). Pre-emption is a later
 * milestone and changes nothing in this file except who calls yield.
 *
 * Thread 0 is the caller of k_thread_start(), the kernel's own context;
 * it cannot exit, and k_thread_start() returns to it once every other
 * thread has.
 */

#include <unix/kernel/k_thread.h>

#include <hal/hal.h>

#define K_MAX_THREADS 8

struct k_thread {
    const char *name;
    void (*fn)(void *);
    void *arg;
    uintptr_t stack_top;
    uintptr_t sp;     /* what hal_ctx_switch saves; hal_ctx_make makes it */
    bool started;     /* sp is valid (a running or once-run thread) */
    bool runnable;    /* false once the thread exited */
};

static struct k_thread s_threads[K_MAX_THREADS];
/* Index 0 is reserved for the caller of k_thread_start(), so the count
 * starts at one and created threads take the following slots. */
static unsigned s_count = 1;
static unsigned s_current;   /* index of the running thread */
static bool s_running;      /* inside k_thread_start() */

static int pick_next(void)
{
    for (unsigned i = 1; i < s_count; i++) {
        unsigned idx = (s_current + i) % s_count;
        if (s_threads[idx].runnable) {
            return (int)idx;
        }
    }
    return -1;
}

static void switch_to(unsigned next)
{
    unsigned cur = s_current;
    if (!s_threads[next].started) {
        s_threads[next].sp = hal_ctx_make(s_threads[next].stack_top, s_threads[next].fn,
                                          s_threads[next].arg);
        s_threads[next].started = true;
    }
    s_current = next;
    /* Interrupts stay masked while the stack pointer changes hands; the
     * thread that resumes restores its own previous mask on the way out
     * of its yield. */
    hal_ctx_switch(&s_threads[cur].sp, s_threads[next].sp);
}

k_thread *k_thread_create(const char *name, void (*fn)(void *), void *arg, void *stack,
                          size_t stack_size)
{
    if (s_running) {
        hal_panic("k_thread_create(%s) while threads run", name);
    }
    if (s_count >= K_MAX_THREADS) {
        hal_panic("k_thread_create(%s): more than %d threads", name, K_MAX_THREADS - 1);
    }
    struct k_thread *t = &s_threads[s_count];
    s_count++;
    t->name = name;
    t->fn = fn;
    t->arg = arg;
    t->stack_top = (uintptr_t)stack + stack_size;
    t->sp = 0;
    t->started = false;
    t->runnable = true;
    return t;
}

k_thread *k_thread_self(void)
{
    return s_running ? &s_threads[s_current] : &s_threads[0];
}

const char *k_thread_name(const k_thread *t)
{
    return t->name;
}

bool k_thread_yield(void)
{
    if (hal_in_isr()) {
        hal_panic("k_thread_yield from an interrupt handler");
    }
    if (!s_running) {
        return false;
    }
    int next = pick_next();
    if (next < 0) {
        return false;
    }
    bool prev = hal_critical_enter();
    switch_to((unsigned)next);
    hal_critical_exit(prev);
    return true;
}

void k_thread_exit(void)
{
    if (!s_running || s_current == 0) {
        hal_panic("k_thread_exit from %s", s_threads[s_current].name);
    }
    bool prev = hal_critical_enter();
    s_threads[s_current].runnable = false;
    int next = pick_next();
    if (next < 0) {
        hal_panic("k_thread_exit with nothing left to run");
    }
    switch_to((unsigned)next);
    (void)prev;
    hal_panic("thread %s resumed after exit", s_threads[s_current].name);
}

void k_thread_start(void)
{
    if (s_running) {
        hal_panic("k_thread_start twice");
    }
    s_running = true;
    /* Index 0 is the caller: running, never switched, never exited. */
    s_threads[0].name = "main";
    s_threads[0].started = true;
    s_threads[0].runnable = true;
    s_current = 0;
    while (k_thread_yield()) {
    }
    s_running = false;
}

unsigned k_thread_count(void)
{
    return s_count - 1u;
}
