/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * Counters and alarms.
 *
 * A counter is the kernel tick. An alarm is a deadline on that counter
 * that either activates a task, sets an event or calls a function, and
 * may repeat with a cycle. Expiry is handled from the kernel's tick hook,
 * in interrupt context, which is where the standard puts it.
 *
 * Not implemented: schedule tables. An alarm with a cycle covers the
 * periodic case; a schedule table is a list of such alarms on a shared
 * timeline, and it would be a second list walked in os_alarm_tick().
 */

#include <rtos/compat/autosar/Os.h>
#include <hal/hal.h>
#include <rtos/kernel/k_sched.h>

#include "os_internal.h"

static uint32_t s_counter;      /* the counter: kernel ticks since StartOS would be the exact value; the tick hook counts */

static void alarm_expire(Os_AlarmControlType *a)
{
    if (a->cycle != 0u) {
        a->start += a->cycle;
    } else {
        a->active = false;
    }
    switch (a->action) {
    case OS_ALARM_ACTION_ACTIVATE:
        (void)ActivateTask(a->task);
        break;
    case OS_ALARM_ACTION_SETEVENT:
        (void)SetEvent(a->task, a->mask);
        break;
    case OS_ALARM_ACTION_CALLBACK:
        a->callback();
        break;
    default:
        break;
    }
}

/* Called from the kernel tick with interrupts masked; `ticks` is the number
 * of ticks the call stands for (more than one after the idle task slept).
 * An alarm whose deadline lies inside that span expires once for the span;
 * a periodic alarm then continues from its next multiple. */
void os_alarm_tick(uint32_t ticks)
{
    s_counter += ticks;
    for (Os_AlarmControlType *const *p = os_alarm_table; *p != NULL; p++) {
        Os_AlarmControlType *a = *p;
        while (a->active && (int32_t)(s_counter - a->start) >= 0) {
            alarm_expire(a);
        }
    }
}

/* Ticks until the earliest active alarm, 0 when none is active: the
 * kernel's idle task sleeps no longer than this. */
uint32_t os_alarm_next(void)
{
    uint32_t best = 0;
    for (Os_AlarmControlType *const *p = os_alarm_table; *p != NULL; p++) {
        Os_AlarmControlType *a = *p;
        if (!a->active) {
            continue;
        }
        int32_t left = (int32_t)(a->start - s_counter);
        if (left <= 0) {
            return 1;
        }
        if (best == 0u || (uint32_t)left < best) {
            best = (uint32_t)left;
        }
    }
    return best;
}

StatusType SetRelAlarm(AlarmType id, TickType increment, TickType cycle)
{
    return SetAbsAlarm(id, s_counter + increment, cycle);
}

StatusType SetAbsAlarm(AlarmType id, TickType start, TickType cycle)
{
    if (id == NULL) {
        return os_error(E_OS_ID);
    }
    bool crit = hal_critical_enter();
    if (id->active) {
        hal_critical_exit(crit);
        return os_error(E_OS_STATE);
    }
    id->start = start;
    id->cycle = cycle;
    id->active = true;
    hal_critical_exit(crit);
    return E_OK;
}

StatusType CancelAlarm(AlarmType id)
{
    if (id == NULL) {
        return os_error(E_OS_ID);
    }
    bool crit = hal_critical_enter();
    if (!id->active) {
        hal_critical_exit(crit);
        return os_error(E_OS_NOFUNC);
    }
    id->active = false;
    hal_critical_exit(crit);
    return E_OK;
}

StatusType GetAlarm(AlarmType id, TickType *ticks)
{
    if (id == NULL || ticks == NULL) {
        return os_error(E_OS_ID);
    }
    bool crit = hal_critical_enter();
    if (!id->active) {
        hal_critical_exit(crit);
        return os_error(E_OS_NOFUNC);
    }
    *ticks = id->start - s_counter;
    hal_critical_exit(crit);
    return E_OK;
}

StatusType IncrementCounter(CounterType id)
{
    if (id != SystemTimer) {
        return os_error(E_OS_ID);
    }
    /* The kernel tick already increments the counter; an interrupt that
     * drives its own counter would call this, and here it would only
     * double count. The service exists so the configuration compiles. */
    return E_OK;
}

StatusType GetCounterValue(CounterType id, TickType *value)
{
    if (id != SystemTimer || value == NULL) {
        return os_error(E_OS_ID);
    }
    bool crit = hal_critical_enter();
    *value = s_counter;
    hal_critical_exit(crit);
    return E_OK;
}

StatusType GetElapsedValue(CounterType id, TickType *value, TickType *elapsed)
{
    if (id != SystemTimer || value == NULL || elapsed == NULL) {
        return os_error(E_OS_ID);
    }
    TickType now;
    StatusType s = GetCounterValue(id, &now);
    if (s != E_OK) {
        return s;
    }
    *elapsed = now - *value;
    *value = now;
    return E_OK;
}

void os_alarms_autostart(AppModeType mode)
{
    for (Os_AlarmControlType *const *p = os_alarm_table; *p != NULL; p++) {
        Os_AlarmControlType *a = *p;
        if (a->autostart && (a->autostart_mode == 0u || a->autostart_mode == mode)) {
            (void)SetRelAlarm(a, a->autostart_start, a->autostart_cycle);
        }
    }
}
