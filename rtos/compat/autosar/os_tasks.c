/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * Task management: activation, termination, states.
 *
 * The one translation this file makes: an AUTOSAR task is declared once
 * and runs once per activation, while an anvil task exists for exactly one
 * run of its entry function. So each activation creates a kernel task
 * over the declared task's stack, and termination is the kernel task
 * ending. The stack is reused; the control block keeps the state.
 */

#include <rtos/compat/autosar/Os.h>
#include <hal/hal.h>
#include <rtos/kernel/k_sched.h>

#include "os_internal.h"

static void trampoline(void *arg)
{
    Os_TaskControlType *t = arg;
    t->state = RUNNING;
    t->entry();
    /* The body returned without TerminateTask: the standard forbids it,
     * and real OSes trap on it. Here the task is simply suspended. */
    t->state = SUSPENDED;
    t->handle = NULL;
}

StatusType ActivateTask(TaskType id)
{
    if (id == NULL) {
        return os_error(E_OS_ID);
    }
    if (id->prio >= K_PRIO_LEVELS - 1u) {
        return os_error(E_OS_VALUE);
    }
    bool crit = hal_critical_enter();
    /* Single activation only: an activation limit above one would need a
     * queue of pending activations per task. */
    if (id->state != SUSPENDED) {
        hal_critical_exit(crit);
        return os_error(E_OS_LIMIT);
    }
    /* Events do not survive a suspension. */
    k_event_clear(&id->events, K_EVENT_ALL_MASK);
    id->held_count = 0;
    id->spinlock_order = 0;
    id->state = READY;
    id->handle = k_task_create(id->name, id->prio, trampoline, id, id->stack, id->stack_words);
    hal_critical_exit(crit);
    return E_OK;
}

StatusType TerminateTask(void)
{
    if (hal_in_isr()) {
        return os_error(E_OS_CALLLEVEL);
    }
    Os_TaskControlType *t = os_current_task();
    if (t == NULL) {
        return os_error(E_OS_CALLLEVEL);
    }
    t->state = SUSPENDED;
    t->handle = NULL;
    k_task_exit();
}

StatusType ChainTask(TaskType id)
{
    StatusType s = ActivateTask(id);
    if (s != E_OK) {
        return s;
    }
    return TerminateTask();
}

StatusType Schedule(void)
{
    if (hal_in_isr()) {
        return os_error(E_OS_CALLLEVEL);
    }
    k_yield();
    return E_OK;
}

StatusType GetTaskID(TaskRefType id)
{
    if (id == NULL) {
        return os_error(E_OS_ID);
    }
    *id = os_current_task();
    return E_OK;
}

StatusType GetTaskState(TaskType id, TaskStateRefType state)
{
    if (id == NULL || state == NULL) {
        return os_error(E_OS_ID);
    }
    *state = id->state;
    return E_OK;
}

void os_tasks_autostart(AppModeType mode)
{
    (void)mode;
    for (Os_TaskControlType *const *p = os_task_table; *p != NULL; p++) {
        if ((*p)->autostart) {
            ActivateTask(*p);
        }
    }
}
