/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * FreeRTOS semaphore API.
 *
 * Wart reproduced: FreeRTOS has one handle type for binary semaphores,
 * counting semaphores and mutexes, and xSemaphoreTake decides at run time
 * what the object is. anvil keeps k_sem and k_mutex apart because a mutex
 * has an owner and a semaphore does not. The compat layer restores the
 * single handle with a kind field, which is exactly what FreeRTOS does
 * internally with its queue type.
 */

#pragma once

#include <rtos/compat/freertos/FreeRTOS.h>
#include <rtos/kernel/k_mutex.h>
#include <rtos/kernel/k_sem.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    compatSEM_BINARY = 1,
    compatSEM_COUNTING,
    compatSEM_MUTEX,
} compat_sem_kind;

typedef struct xSemaphoreData {
    uint8_t kind;
    union {
        k_sem sem;
        k_mutex mutex;
    } u;
} StaticSemaphore_t;

typedef StaticSemaphore_t *SemaphoreHandle_t;

/* A binary semaphore starts empty: take blocks until the first give. */
SemaphoreHandle_t xSemaphoreCreateBinaryStatic(StaticSemaphore_t *pxSemaphoreBuffer);
SemaphoreHandle_t xSemaphoreCreateCountingStatic(UBaseType_t uxMaxCount, UBaseType_t uxInitialCount,
                                                 StaticSemaphore_t *pxSemaphoreBuffer);
/* A FreeRTOS mutex is recursive; anvil's is not and panics on relock. See
 * docs/HISTORY.md for why. */
SemaphoreHandle_t xSemaphoreCreateMutexStatic(StaticSemaphore_t *pxSemaphoreBuffer);

BaseType_t xSemaphoreTake(SemaphoreHandle_t h, TickType_t ticksToWait);
BaseType_t xSemaphoreTakeFromISR(SemaphoreHandle_t h, BaseType_t *pxHigherPriorityTaskWoken);
BaseType_t xSemaphoreGive(SemaphoreHandle_t h);
BaseType_t xSemaphoreGiveFromISR(SemaphoreHandle_t h, BaseType_t *pxHigherPriorityTaskWoken);

#ifdef __cplusplus
}
#endif
