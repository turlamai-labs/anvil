/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * Shared pieces of the FreeRTOS compatibility layer: priority mapping and
 * nested critical sections. Nothing here knows about tasks or queues.
 */

#include <rtos/compat/freertos/FreeRTOS.h>

static uint8_t s_crit_depth;

uint8_t compat_prio(UBaseType_t freertos_prio)
{
    if (freertos_prio >= configMAX_PRIORITIES) {
        hal_panic("FreeRTOS priority %u exceeds configMAX_PRIORITIES %u",
                  (unsigned)freertos_prio, (unsigned)configMAX_PRIORITIES);
    }
    return (uint8_t)(K_PRIO_LEVELS - 2u - freertos_prio);
}

/* FreeRTOS tracks nesting per task in its port; here the depth is safe as
 * a single counter because interrupts are masked for the whole section,
 * so no other task can be inside one at the same time. */
void vTaskEnterCritical(void)
{
    (void)hal_critical_enter();
    s_crit_depth++;
}

void vTaskExitCritical(void)
{
    if (s_crit_depth == 0) {
        hal_panic("taskEXIT_CRITICAL without a matching entry");
    }
    if (--s_crit_depth == 0) {
        hal_irq_enable();
    }
}
