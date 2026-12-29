/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * FreeRTOS queue API: two semaphores and a ring of copied items.
 *
 * `pxHigherPriorityTaskWoken` is accepted for source compatibility and
 * always set to pdFALSE: on anvil a wake from an ISR pends the context
 * switch itself, so the caller does not need to ask for one afterwards.
 */

#include <rtos/compat/freertos/queue.h>
#include <lib/string.h>

QueueHandle_t xQueueCreateStatic(UBaseType_t uxLength, UBaseType_t uxItemSize,
                                 uint8_t *pucQueueStorage, StaticQueue_t *pxQueueBuffer)
{
    if (uxLength == 0 || uxItemSize == 0 || pucQueueStorage == NULL || pxQueueBuffer == NULL) {
        return NULL;
    }
    k_sem_init(&pxQueueBuffer->used, 0, uxLength);
    k_sem_init(&pxQueueBuffer->free, uxLength, uxLength);
    pxQueueBuffer->storage = pucQueueStorage;
    pxQueueBuffer->item_size = uxItemSize;
    pxQueueBuffer->length = uxLength;
    pxQueueBuffer->head = 0;
    return pxQueueBuffer;
}

static void copy_in(StaticQueue_t *q, const void *item)
{
    taskENTER_CRITICAL();
    size_t tail = (q->head + k_sem_count(&q->used)) % q->length;
    memcpy(q->storage + tail * q->item_size, item, q->item_size);
    taskEXIT_CRITICAL();
}

BaseType_t xQueueSend(QueueHandle_t q, const void *pvItemToQueue, TickType_t ticksToWait)
{
    if (!k_sem_take(&q->free, ticksToWait)) {
        return pdFAIL;
    }
    copy_in(q, pvItemToQueue);
    k_sem_give(&q->used);
    return pdPASS;
}

BaseType_t xQueueSendFromISR(QueueHandle_t q, const void *pvItemToQueue,
                             BaseType_t *pxHigherPriorityTaskWoken)
{
    if (pxHigherPriorityTaskWoken != NULL) {
        *pxHigherPriorityTaskWoken = pdFALSE;
    }
    return xQueueSend(q, pvItemToQueue, 0);
}

BaseType_t xQueueReceive(QueueHandle_t q, void *pvBuffer, TickType_t ticksToWait)
{
    if (!k_sem_take(&q->used, ticksToWait)) {
        return pdFAIL;
    }
    taskENTER_CRITICAL();
    if (pvBuffer != NULL) {
        memcpy(pvBuffer, q->storage + q->head * q->item_size, q->item_size);
    }
    q->head = (q->head + 1) % q->length;
    taskEXIT_CRITICAL();
    k_sem_give(&q->free);
    return pdPASS;
}

BaseType_t xQueueReceiveFromISR(QueueHandle_t q, void *pvBuffer,
                                BaseType_t *pxHigherPriorityTaskWoken)
{
    if (pxHigherPriorityTaskWoken != NULL) {
        *pxHigherPriorityTaskWoken = pdFALSE;
    }
    return xQueueReceive(q, pvBuffer, 0);
}

UBaseType_t uxQueueMessagesWaiting(QueueHandle_t q)
{
    return (UBaseType_t)k_sem_count(&q->used);
}
