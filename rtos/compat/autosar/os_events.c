/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * Events: a per-task event group and the four calls on it.
 *
 * Wart reproduced: only extended tasks may wait. A basic task that calls
 * WaitEvent gets E_OS_ACCESS, because its control block carries no
 * event group in the standard's model of the world; here it carries one
 * anyway and the rule is enforced by a flag.
 */

#include <rtos/compat/autosar/Os.h>
#include <hal/hal.h>

#include "os_internal.h"

StatusType SetEvent(TaskType id, EventMaskType mask)
{
    if (id == NULL) {
        return os_error(E_OS_ID);
    }
    if (!id->extended) {
        return os_error(E_OS_ACCESS);
    }
    if (id->state == SUSPENDED) {
        return os_error(E_OS_STATE);
    }
    k_event_set(&id->events, mask);
    return E_OK;
}

StatusType ClearEvent(EventMaskType mask)
{
    Os_TaskControlType *t = os_current_task();
    if (t == NULL) {
        return os_error(E_OS_CALLLEVEL);
    }
    if (!t->extended) {
        return os_error(E_OS_ACCESS);
    }
    k_event_clear(&t->events, mask);
    return E_OK;
}

StatusType GetEvent(TaskType id, EventMaskRefType mask)
{
    if (id == NULL || mask == NULL) {
        return os_error(E_OS_ID);
    }
    if (!id->extended) {
        return os_error(E_OS_ACCESS);
    }
    if (id->state == SUSPENDED) {
        return os_error(E_OS_STATE);
    }
    *mask = k_event_get(&id->events);
    return E_OK;
}

StatusType WaitEvent(EventMaskType mask)
{
    Os_TaskControlType *t = os_current_task();
    if (hal_in_isr() || t == NULL) {
        return os_error(E_OS_CALLLEVEL);
    }
    if (!t->extended) {
        return os_error(E_OS_ACCESS);
    }
    if (mask == 0u) {
        return os_error(E_OS_VALUE);
    }
    /* A waiting task must not hold a resource or a spinlock: it would
     * block everything that needs them. */
    if (t->held_count != 0) {
        return os_error(E_OS_RESOURCE);
    }
    if (t->spinlock_order != 0) {
        return os_error(E_OS_SPINLOCK);
    }
    t->state = WAITING;
    /* Any of the mask's bits releases the wait; the bits stay set so
     * GetEvent can read them and ClearEvent can drop them. */
    (void)k_event_wait(&t->events, mask, false, false, K_WAIT_FOREVER);
    t->state = RUNNING;
    return E_OK;
}
