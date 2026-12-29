/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * FreeRTOS queue API.
 *
 * Wart reproduced: a FreeRTOS queue copies `item_size` bytes in and out of
 * its own storage; anvil's k_queue passes pointers the caller owns. The
 * compat queue rebuilds the copying behaviour from two semaphores and a
 * ring: `free` counts empty cells, `used` holds items waiting to be read.
 * That construction is the textbook one, and it is worth reading next to
 * k_queue.c to see why the kernel version is shorter: it moved the copy
 * out to the caller.
 */

#pragma once

#include <rtos/compat/freertos/FreeRTOS.h>
#include <rtos/kernel/k_sem.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct xQueueControl {
    k_sem used;          /* items in the ring */
    k_sem free;          /* empty cells in the ring */
    uint8_t *storage;    /* uxLength * uxItemSize bytes, caller-owned */
    size_t item_size;
    size_t length;
    size_t head;         /* index of the oldest item */
} StaticQueue_t;

typedef StaticQueue_t *QueueHandle_t;

/* `pucQueueStorage` must hold `uxLength * uxItemSize` bytes. Returns NULL
 * on bad arguments. */
QueueHandle_t xQueueCreateStatic(UBaseType_t uxLength, UBaseType_t uxItemSize,
                                 uint8_t *pucQueueStorage, StaticQueue_t *pxQueueBuffer);

/* Sends a copy of `pvItemToQueue`. Returns pdFAIL on timeout. */
BaseType_t xQueueSend(QueueHandle_t q, const void *pvItemToQueue, TickType_t ticksToWait);
BaseType_t xQueueSendFromISR(QueueHandle_t q, const void *pvItemToQueue, BaseType_t *pxHigherPriorityTaskWoken);

/* Copies the oldest item to `pvBuffer`. Returns pdFAIL on timeout. */
BaseType_t xQueueReceive(QueueHandle_t q, void *pvBuffer, TickType_t ticksToWait);
BaseType_t xQueueReceiveFromISR(QueueHandle_t q, void *pvBuffer, BaseType_t *pxHigherPriorityTaskWoken);

UBaseType_t uxQueueMessagesWaiting(QueueHandle_t q);

#ifdef __cplusplus
}
#endif
