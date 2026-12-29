/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * Task management: static task pool, initial stack frame construction,
 * blocking and termination. Instruction-set independent.
 */

#include <hal/hal.h>
#include <rtos/kernel/k_config.h>
#include <rtos/kernel/k_sched.h>
#include <rtos/kernel/k_task.h>
#include <rtos/kernel/k_timer.h>

static k_task s_pool[K_MAX_TASKS];
static uint32_t s_idle_stack[K_IDLE_STACK_WORDS];
static bool s_started;

k_task *k_task_pool(void)
{
    return s_pool;
}

uint8_t k_task_pool_size(void)
{
    return K_MAX_TASKS;
}

/* The idle task is where power is saved. With interrupts masked it asks the
 * scheduler how long it may sleep, has the HAL stop the tick and load a
 * one-shot timer for that long, sleeps until an interrupt, then counts the
 * ticks that passed while the tick was stopped and hands them to the
 * scheduler in one go. Nothing runs in between: a task that became ready
 * did so in the interrupt that woke the CPU. */
static void idle_entry(void *arg)
{
    (void)arg;
    for (;;) {
        bool crit = hal_critical_enter();
        bool stopped = hal_tick_sleep(k_sched_next_wake());
        hal_wait_for_interrupt();
        uint32_t elapsed = hal_tick_wake();
        if (stopped) {
            k_sched_idle_slept(elapsed);
        }
        k_sched_tick_n(elapsed);
        hal_critical_exit(crit);
    }
}

void k_idle_stats(uint32_t *sleeps, uint32_t *ticks_asleep)
{
    k_sched_idle_stats(sleeps, ticks_asleep);
}

k_task *k_task_create(const char *name, uint8_t prio, void (*entry)(void *), void *arg,
                      uint32_t *stack, size_t stack_words)
{
    if (prio >= K_PRIO_LEVELS || stack_words < K_MIN_STACK_WORDS || entry == NULL) {
        hal_panic("k_task_create(%s): bad arguments", name ? name : "?");
    }

    bool crit = hal_critical_enter();
    k_task *t = NULL;
    for (uint8_t i = 0; i < K_MAX_TASKS; i++) {
        if (s_pool[i].state == K_UNUSED) {
            t = &s_pool[i];
            break;
        }
    }
    if (t == NULL) {
        hal_critical_exit(crit);
        hal_panic("k_task_create(%s): task table full (%u tasks)", name ? name : "?", K_MAX_TASKS);
    }

    t->prio = prio;
    t->base_prio = prio;
    t->wake_tick = 0;
    t->slice_ticks = K_SLICE_TICKS;
    t->name = name;

    /* Initial exception frame, built from the top of the stack downwards:
     *   xPSR, PC, LR, r12, r3, r2, r1, r0          (hardware frame)
     *   EXC_RETURN                                   (restored into LR by the port)
     *   r4..r11                                      (software frame)
     * The port's switch handler pops in the reverse order, so this layout is
     * the contract between k_task_create() and hal/arm-m/port.S. */
    uint32_t *sp = stack + stack_words;
    sp = (uint32_t *)((uintptr_t)sp & ~(uintptr_t)7u);
    *--sp = 0x01000000u;            /* xPSR: Thumb bit set */
    *--sp = (uint32_t)entry;        /* PC */
    *--sp = (uint32_t)k_task_exit;  /* LR: a task that returns terminates */
    *--sp = 0;                      /* r12 */
    *--sp = 0;                      /* r3 */
    *--sp = 0;                      /* r2 */
    *--sp = 0;                      /* r1 */
    *--sp = (uint32_t)arg;          /* r0 */
    *--sp = 0xFFFFFFFDu;            /* EXC_RETURN: thread mode, PSP, basic frame */
    sp -= 8;                        /* r4..r11 */
    memset(sp, 0, 8 * sizeof(uint32_t));
    t->sp = sp;

    t->state = K_READY;
    k_sched_insert_ready(t);
    if (s_started) {
        k_sched_preempt_check();
    }
    hal_critical_exit(crit);
    return t;
}

void k_start(void)
{
    k_timer_task_create();
    k_task_create("idle", K_PRIO_LOWEST, idle_entry, NULL, s_idle_stack, K_IDLE_STACK_WORDS);
    k_cur = NULL;
    s_started = true;
    hal_irq_enable();
    hal_context_switch();
    /* PendSV does not return here: it loads the first task and switches to
     * thread mode with that task's PSP. This stack is abandoned. */
    for (;;) {
    }
}

void k_yield(void)
{
    bool crit = hal_critical_enter();
    k_cur->slice_ticks = K_SLICE_TICKS;
    k_sched_remove(k_cur);
    k_sched_insert_ready(k_cur);
    hal_context_switch();
    hal_critical_exit(crit);
}

void k_sleep(uint32_t ticks)
{
    if (ticks == 0) {
        k_yield();
        return;
    }
    bool crit = hal_critical_enter();
    k_task *t = k_cur;
    t->wake_tick = k_sched_ticks() + ticks;
    t->state = K_BLOCKED_SLEEP;
    k_sched_remove(t);
    hal_context_switch();
    hal_critical_exit(crit);
}

void k_task_exit(void)
{
    bool crit = hal_critical_enter();
    k_cur->state = K_UNUSED;
    k_sched_remove(k_cur);
    hal_context_switch();
    hal_critical_exit(crit);
    for (;;) {
        /* Switch is pending; never reached. */
    }
}

uint32_t k_ticks(void)
{
    return k_sched_ticks();
}

k_task *k_current(void)
{
    return k_cur;
}

/* Tick ISR: the HAL vector calls this on every SysTick. */
void hal_tick_isr(void)
{
    k_sched_tick();
}
