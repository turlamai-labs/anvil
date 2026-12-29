/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * StartOS, ShutdownOS, the hooks and the shared helpers.
 */

#include <rtos/compat/autosar/Os.h>
#include <hal/hal.h>
#include <rtos/kernel/k_sched.h>

#include "os_internal.h"

uint32_t os_error_service;
static AppModeType s_app_mode;

/* Called from every service that returns an error. The standard routes
 * this through the generated wrappers so ErrorHook sees the service id;
 * here the id is left in os_error_service for the hook to read. */
StatusType os_error(StatusType s)
{
    if (s != E_OK) {
        os_error_service = (uint32_t)s;
#if OS_USE_ERROR_HOOK
        ErrorHook(s);
#endif
    }
    return s;
}

Os_TaskControlType *os_current_task(void)
{
    for (Os_TaskControlType *const *p = os_task_table; *p != NULL; p++) {
        if ((*p)->state == RUNNING && (*p)->handle == k_current()) {
            return *p;
        }
    }
    return NULL;
}

__attribute__((weak)) void StartupHook(void) {}
__attribute__((weak)) void ShutdownHook(StatusType error) { (void)error; }
__attribute__((weak)) void ErrorHook(StatusType error) { (void)error; }

__attribute__((noreturn)) void StartOS(AppModeType mode)
{
    s_app_mode = mode;
#if OS_USE_STARTUP_HOOK
    StartupHook();
#endif
    for (const Os_IsrConfigType *p = os_isr_table; p->handler != NULL; p++) {
        hal_irq_attach(p->irq, p->handler);
    }
    os_alarms_autostart(mode);
    os_tasks_autostart(mode);
    /* Alarms expire from the kernel tick, in interrupt context, and the
     * idle task sleeps no longer than the earliest alarm. */
    k_sched_set_tick_hook(os_alarm_tick);
    k_sched_set_wake_hook(os_alarm_next);
    k_start();
}

__attribute__((noreturn)) void ShutdownOS(StatusType error)
{
    bool crit = hal_critical_enter();
    k_sched_set_tick_hook(NULL);
    k_sched_set_wake_hook(NULL);
    hal_critical_exit(crit);
#if OS_USE_SHUTDOWN_HOOK
    ShutdownHook(error);
#else
    (void)error;
#endif
    /* No power controller in the HAL yet: stop with interrupts masked. */
    hal_irq_disable();
    for (;;) {
    }
}

AppModeType GetActiveApplicationMode(void)
{
    return s_app_mode;
}
