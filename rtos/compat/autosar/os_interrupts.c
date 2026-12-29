/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * Interrupt control.
 *
 * Wart reproduced: the standard has three pairs. Disable/EnableAllInterrupts
 * is the plain one. Suspend/ResumeAllInterrupts nests: the outermost
 * suspend masks, the innermost resume restores. Suspend/ResumeOSInterrupts
 * masks only the interrupts that may call OS services and leaves category
 * 1 handlers running; this port has no category 1 handlers, so it is the
 * same as the All pair. The third pair exists so the code compiles.
 */

#include <rtos/compat/autosar/Os.h>
#include <hal/hal.h>

#include "os_internal.h"

void DisableAllInterrupts(void)
{
    hal_irq_disable();
}

void EnableAllInterrupts(void)
{
    hal_irq_enable();
}

static uint8_t s_suspend_depth;
static bool s_suspend_saved;

void SuspendAllInterrupts(void)
{
    bool was = hal_critical_enter();
    if (s_suspend_depth == 0) {
        s_suspend_saved = was;
    }
    s_suspend_depth++;
}

void ResumeAllInterrupts(void)
{
    if (s_suspend_depth == 0) {
        (void)os_error(E_OS_DISABLEDINT);
        return;
    }
    if (--s_suspend_depth == 0 && s_suspend_saved) {
        hal_irq_enable();
    }
}

void SuspendOSInterrupts(void)
{
    SuspendAllInterrupts();
}

void ResumeOSInterrupts(void)
{
    ResumeAllInterrupts();
}
