/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * FreeRTOS task API on top of rtos/kernel/k_task.h. The only translation
 * is the priority direction; see compat_prio() in FreeRTOS.c.
 */

#include <rtos/compat/freertos/task.h>

TaskHandle_t xTaskCreateStatic(TaskFunction_t fn, const char *name, uint32_t usStackDepth,
                               void *pvParameters, UBaseType_t uxPriority,
                               StackType_t *puxStackBuffer, StaticTask_t *pxTaskBuffer)
{
    (void)pxTaskBuffer;
    return k_task_create(name, compat_prio(uxPriority), fn, pvParameters,
                         puxStackBuffer, usStackDepth);
}

void vTaskDelay(TickType_t ticks)
{
    k_sleep(ticks);
}

void vTaskDelete(TaskHandle_t task)
{
    if (task != NULL && task != k_current()) {
        hal_panic("vTaskDelete: only the calling task may delete itself");
    }
    k_task_exit();
}

TickType_t xTaskGetTickCount(void)
{
    return k_ticks();
}

TaskHandle_t xTaskGetCurrentTaskHandle(void)
{
    return k_current();
}

void vTaskStartScheduler(void)
{
    k_start();
}
