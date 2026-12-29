/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * Resources: mutual exclusion with a priority ceiling.
 *
 * Wart reproduced: the standard asks for a priority ceiling, a priority
 * computed at configuration time that the holder runs at while it owns
 * the resource. The kernel's mutex gives priority inheritance instead:
 * the holder runs at the highest priority of its waiters. Inheritance
 * needs no configuration and is never wrong; a ceiling that is set too
 * low is. This layer uses the kernel's inheritance and reports the
 * configured ceiling only as a check.
 *
 * Rules kept from the standard: resources are released in reverse order
 * of acquisition, a resource is not taken twice, and the caller that
 * releases must be the owner.
 */

#include <rtos/compat/autosar/Os.h>
#include <hal/hal.h>

#include "os_internal.h"

StatusType GetResource(ResourceType id)
{
    Os_TaskControlType *t = os_current_task();
    if (hal_in_isr()) {
        return os_error(E_OS_CALLLEVEL);
    }
    if (t == NULL) {
        return os_error(E_OS_CALLLEVEL);
    }
    if (id >= os_resource_count || os_resources[id].mutex.owner == k_current()) {
        return os_error(E_OS_ID);
    }
    if (t->held_count >= OS_MAX_RESOURCE_NESTING) {
        return os_error(E_OS_LIMIT);
    }
    if (!k_mutex_lock(&os_resources[id].mutex, K_WAIT_FOREVER)) {
        return os_error(E_OS_STATE);
    }
    t->held[t->held_count++] = id;
    return E_OK;
}

StatusType ReleaseResource(ResourceType id)
{
    Os_TaskControlType *t = os_current_task();
    if (hal_in_isr() || t == NULL) {
        return os_error(E_OS_CALLLEVEL);
    }
    if (id >= os_resource_count) {
        return os_error(E_OS_ID);
    }
    if (t->held_count == 0 || t->held[t->held_count - 1] != id) {
        return os_error(E_OS_ACCESS);
    }
    if (!k_mutex_unlock(&os_resources[id].mutex)) {
        return os_error(E_OS_ACCESS);
    }
    t->held_count--;
    return E_OK;
}
