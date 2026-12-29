/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * FreeRTOS semaphore API: one handle, three kinds, dispatched at run time.
 */

#include <rtos/compat/freertos/semphr.h>

SemaphoreHandle_t xSemaphoreCreateBinaryStatic(StaticSemaphore_t *pxSemaphoreBuffer)
{
    pxSemaphoreBuffer->kind = compatSEM_BINARY;
    k_sem_init(&pxSemaphoreBuffer->u.sem, 0, 1);
    return pxSemaphoreBuffer;
}

SemaphoreHandle_t xSemaphoreCreateCountingStatic(UBaseType_t uxMaxCount, UBaseType_t uxInitialCount,
                                                 StaticSemaphore_t *pxSemaphoreBuffer)
{
    pxSemaphoreBuffer->kind = compatSEM_COUNTING;
    k_sem_init(&pxSemaphoreBuffer->u.sem, uxInitialCount, uxMaxCount);
    return pxSemaphoreBuffer;
}

SemaphoreHandle_t xSemaphoreCreateMutexStatic(StaticSemaphore_t *pxSemaphoreBuffer)
{
    pxSemaphoreBuffer->kind = compatSEM_MUTEX;
    k_mutex_init(&pxSemaphoreBuffer->u.mutex);
    return pxSemaphoreBuffer;
}

BaseType_t xSemaphoreTake(SemaphoreHandle_t h, TickType_t ticksToWait)
{
    if (h->kind == compatSEM_MUTEX) {
        return k_mutex_lock(&h->u.mutex, ticksToWait) ? pdPASS : pdFAIL;
    }
    return k_sem_take(&h->u.sem, ticksToWait) ? pdPASS : pdFAIL;
}

BaseType_t xSemaphoreTakeFromISR(SemaphoreHandle_t h, BaseType_t *pxHigherPriorityTaskWoken)
{
    if (pxHigherPriorityTaskWoken != NULL) {
        *pxHigherPriorityTaskWoken = pdFALSE;
    }
    /* A blocking take is impossible in an ISR; FreeRTOS would assert. */
    return xSemaphoreTake(h, 0);
}

BaseType_t xSemaphoreGive(SemaphoreHandle_t h)
{
    if (h->kind == compatSEM_MUTEX) {
        return k_mutex_unlock(&h->u.mutex) ? pdPASS : pdFAIL;
    }
    k_sem_give(&h->u.sem);
    return pdPASS;
}

BaseType_t xSemaphoreGiveFromISR(SemaphoreHandle_t h, BaseType_t *pxHigherPriorityTaskWoken)
{
    if (pxHigherPriorityTaskWoken != NULL) {
        *pxHigherPriorityTaskWoken = pdFALSE;
    }
    return xSemaphoreGive(h);
}
