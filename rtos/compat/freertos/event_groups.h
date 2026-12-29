/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * FreeRTOS event group API. Maps to rtos/kernel/k_event.h directly; the
 * only difference is that xEventGroupWaitBits returns the group's bits
 * before clearing, while k_event_wait returns the bits that satisfied the
 * wait.
 */

#pragma once

#include <rtos/compat/freertos/FreeRTOS.h>
#include <rtos/kernel/k_event.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct k_event StaticEventGroup_t;
typedef StaticEventGroup_t *EventGroupHandle_t;

EventGroupHandle_t xEventGroupCreateStatic(StaticEventGroup_t *pxEventGroupBuffer);

EventBits_t xEventGroupSetBits(EventGroupHandle_t h, EventBits_t bitsToSet);
EventBits_t xEventGroupClearBits(EventGroupHandle_t h, EventBits_t bitsToClear);

/* Returns the bits that satisfied the wait, or 0 on timeout. */
EventBits_t xEventGroupWaitBits(EventGroupHandle_t h, EventBits_t bitsToWaitFor,
                               BaseType_t xClearOnExit, BaseType_t xWaitForAllBits,
                               TickType_t ticksToWait);

EventBits_t xEventGroupGetBits(EventGroupHandle_t h);

#ifdef __cplusplus
}
#endif
