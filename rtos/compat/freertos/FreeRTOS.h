/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * FreeRTOS-compatible API on top of the anvil RTOS kernel. This is the
 * one place in the tree where a historical interface is welcome; every
 * wart it reproduces is explained next to it and listed in
 * docs/HISTORY.md.
 *
 * This header mirrors FreeRTOS.h: the types and macros every other
 * FreeRTOS header needs. Readers who know FreeRTOS can map each
 * function below to the anvil primitive it calls; the mapping table is
 * in the manual.
 */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <hal/hal.h>
#include <rtos/kernel/k_config.h>

typedef int BaseType_t;
typedef unsigned int UBaseType_t;
typedef uint32_t TickType_t;
typedef uint32_t StackType_t;
typedef uint32_t EventBits_t;

#define pdTRUE 1
#define pdFALSE 0
#define pdPASS 1
#define pdFAIL 0

#define portTICK_PERIOD_MS (1000 / K_TICK_HZ)
#define pdMS_TO_TICKS(ms) ((TickType_t)(((uint64_t)(ms) * K_TICK_HZ) / 1000))

/* FreeRTOS blocks forever on portMAX_DELAY; anvil on K_WAIT_FOREVER. Same
 * value, so the compat layer can pass one for the other. */
#define portMAX_DELAY UINT32_MAX

/* FreeRTOS numbers priorities upwards: 0 is idle and higher is more
 * important. anvil numbers downwards. The compat layer converts with
 * compat_prio(); configMAX_PRIORITIES is how many a FreeRTOS task may ask
 * for, with the lowest anvil level kept for the idle task. */
#define tskIDLE_PRIORITY 0
#define configMAX_PRIORITIES (K_PRIO_LEVELS - 1)

/* Maps a FreeRTOS priority to an anvil priority. Panics above
 * configMAX_PRIORITIES. Declared here because task.h and the demo both
 * need it. */
uint8_t compat_prio(UBaseType_t freertos_prio);

/* Critical sections nest, as they do in FreeRTOS: the first entry masks
 * interrupts and the last exit restores them. */
void vTaskEnterCritical(void);
void vTaskExitCritical(void);
#define taskENTER_CRITICAL() vTaskEnterCritical()
#define taskEXIT_CRITICAL() vTaskExitCritical()

#define portDISABLE_INTERRUPTS() hal_irq_disable()
#define portENABLE_INTERRUPTS() hal_irq_enable()
