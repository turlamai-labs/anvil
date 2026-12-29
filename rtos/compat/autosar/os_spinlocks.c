/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * Spinlocks, on one core.
 *
 * A spinlock exists for cores that cannot block each other: the loser
 * spins until the winner releases. On a single core a spinning task
 * would never let the holder run, so the "spin" is a short section with
 * interrupts masked, which is exactly what a spinlock degenerates to
 * here. What the standard's checks are for is deadlock, and those this
 * file keeps: a lock taken twice on the same core is
 * E_OS_INTERFERENCE_DEADLOCK, a lock taken out of its configured order
 * is E_OS_NESTING_DEADLOCK.
 */

#include <rtos/compat/autosar/Os.h>
#include <hal/hal.h>

#include "os_internal.h"

/* The highest order held on this core, and how many locks are held. */
static uint8_t s_held_order;
static uint8_t s_held_count;

static StatusType take(SpinlockIdType id, bool *got)
{
    if (id >= os_spinlock_count) {
        return os_error(E_OS_ID);
    }
    Os_SpinlockControlType *l = &os_spinlocks[id];
    bool crit = hal_critical_enter();
    if (l->taken) {
        hal_critical_exit(crit);
        *got = false;
        return os_error(E_OS_INTERFERENCE_DEADLOCK);
    }
    if (s_held_count != 0 && l->order <= s_held_order) {
        hal_critical_exit(crit);
        *got = false;
        return os_error(E_OS_NESTING_DEADLOCK);
    }
    l->taken = 1;
    s_held_order = l->order;
    s_held_count++;
    Os_TaskControlType *t = os_current_task();
    if (t != NULL && l->order > t->spinlock_order) {
        t->spinlock_order = l->order;
    }
    *got = true;
    hal_critical_exit(crit);
    return E_OK;
}

StatusType GetSpinlock(SpinlockIdType id)
{
    bool got;
    StatusType s = take(id, &got);
    if (s != E_OK) {
        return s;
    }
    if (!got) {
        /* Only reachable on a core where another holder exists. */
        return os_error(E_OS_INTERFERENCE_DEADLOCK);
    }
    return E_OK;
}

StatusType TryToGetSpinlock(SpinlockIdType id, TryToGetSpinlockType *success)
{
    if (success == NULL) {
        return os_error(E_OS_ID);
    }
    bool got = false;
    StatusType s = take(id, &got);
    if (s == E_OS_INTERFERENCE_DEADLOCK || s == E_OS_NESTING_DEADLOCK) {
        *success = SPINLOCK_NOT_SUCCESS;
        return s;
    }
    *success = got ? SPINLOCK_SUCCESS : SPINLOCK_NOT_SUCCESS;
    return s;
}

StatusType ReleaseSpinlock(SpinlockIdType id)
{
    if (id >= os_spinlock_count) {
        return os_error(E_OS_ID);
    }
    Os_SpinlockControlType *l = &os_spinlocks[id];
    bool crit = hal_critical_enter();
    if (!l->taken || s_held_count == 0 || l->order != s_held_order) {
        hal_critical_exit(crit);
        return os_error(E_OS_ACCESS);
    }
    l->taken = 0;
    s_held_count--;
    s_held_order = 0;
    /* Recompute the order of the lock still held, if any: on this port
     * locks are taken in strict order, so the remaining one is the
     * lowest order that is still taken. */
    for (SpinlockIdType i = 0; i < os_spinlock_count; i++) {
        if (os_spinlocks[i].taken && os_spinlocks[i].order > s_held_order) {
            s_held_order = os_spinlocks[i].order;
        }
    }
    Os_TaskControlType *t = os_current_task();
    if (t != NULL) {
        t->spinlock_order = s_held_count == 0 ? 0 : s_held_order;
    }
    hal_critical_exit(crit);
    return E_OK;
}
