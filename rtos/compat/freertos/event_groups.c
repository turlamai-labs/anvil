/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * FreeRTOS event group API on top of rtos/kernel/k_event.c.
 */

#include <rtos/compat/freertos/event_groups.h>

EventGroupHandle_t xEventGroupCreateStatic(StaticEventGroup_t *pxEventGroupBuffer)
{
    k_event_init(pxEventGroupBuffer);
    return pxEventGroupBuffer;
}

EventBits_t xEventGroupSetBits(EventGroupHandle_t h, EventBits_t bitsToSet)
{
    k_event_set(h, bitsToSet);
    return k_event_get(h);
}

EventBits_t xEventGroupClearBits(EventGroupHandle_t h, EventBits_t bitsToClear)
{
    k_event_clear(h, bitsToClear);
    return k_event_get(h);
}

EventBits_t xEventGroupWaitBits(EventGroupHandle_t h, EventBits_t bitsToWaitFor,
                               BaseType_t xClearOnExit, BaseType_t xWaitForAllBits,
                               TickType_t ticksToWait)
{
    return k_event_wait(h, bitsToWaitFor, xWaitForAllBits != pdFALSE,
                        xClearOnExit != pdFALSE, ticksToWait);
}

EventBits_t xEventGroupGetBits(EventGroupHandle_t h)
{
    return k_event_get(h);
}
