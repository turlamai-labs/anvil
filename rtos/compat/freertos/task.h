/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * FreeRTOS task API. Maps to rtos/kernel/k_task.h one to one.
 *
 * Wart reproduced: FreeRTOS's xTaskCreate allocates the stack and the TCB
 * from a heap. anvil has no heap, so only the static variant exists here.
 * That is not a restriction FreeRTOS users are unfamiliar with: it is what
 * they get with configSUPPORT_DYNAMIC_ALLOCATION set to 0.
 */

#pragma once

#include <rtos/compat/freertos/FreeRTOS.h>
#include <rtos/kernel/k_task.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef void (*TaskFunction_t)(void *);

/* The TCB is the kernel's task. FreeRTOS asks the caller for a TCB buffer
 * as well as a stack; anvil keeps every TCB in its static task table
 * (K_MAX_TASKS in k_config.h), so the buffer argument is accepted for
 * source compatibility and not used. */
typedef struct k_task StaticTask_t;
typedef struct k_task *TaskHandle_t;

/* `usStackDepth` is in StackType_t words, as in FreeRTOS, which on this
 * port are 32-bit. `uxPriority` follows FreeRTOS: 0 is the lowest. */
TaskHandle_t xTaskCreateStatic(TaskFunction_t fn, const char *name, uint32_t usStackDepth,
                               void *pvParameters, UBaseType_t uxPriority,
                               StackType_t *puxStackBuffer, StaticTask_t *pxTaskBuffer);

#define tskNO_AFFINITY 0

void vTaskDelay(TickType_t ticks);

/* Only the calling task may delete itself: vTaskDelete(NULL). */
void vTaskDelete(TaskHandle_t task);

#define taskYIELD() k_yield()

TickType_t xTaskGetTickCount(void);
#define xTaskGetTickCountFromISR() xTaskGetTickCount()

TaskHandle_t xTaskGetCurrentTaskHandle(void);

/* Never returns. */
void vTaskStartScheduler(void);

#ifdef __cplusplus
}
#endif
