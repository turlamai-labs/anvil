/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * Lesson 9: the same kernel through the FreeRTOS API.
 *
 * Nothing new runs here. Every call below is a FreeRTOS name for a
 * primitive from lessons 1 to 8, translated by rtos/compat/freertos/. A reader
 * who knows FreeRTOS can start at this file and read the compat layer
 * backwards to see which anvil primitive each call lands on.
 *
 * Lines the smoke test asserts:
 *   [freertos] received 42 from queue
 *   [freertos] event bits=0x3
 *   [freertos] mutex taken
 */

#include <rtos/compat/freertos/FreeRTOS.h>
#include <rtos/compat/freertos/event_groups.h>
#include <rtos/compat/freertos/queue.h>
#include <rtos/compat/freertos/semphr.h>
#include <rtos/compat/freertos/task.h>

#include <rtos/examples/demos.h>

static StackType_t s_stack_sender[DEMO_STACK_WORDS];
static StackType_t s_stack_receiver[DEMO_STACK_WORDS];
static StackType_t s_stack_setter[DEMO_STACK_WORDS];
static StackType_t s_stack_waiter[DEMO_STACK_WORDS];
static StackType_t s_stack_mutex[DEMO_STACK_WORDS];

/* Accepted by xTaskCreateStatic for source compatibility; anvil keeps the
 * real TCBs in its own table. */
static StaticTask_t s_tcb_sender, s_tcb_receiver, s_tcb_setter, s_tcb_waiter, s_tcb_mutex;

static StaticQueue_t s_queue;
static uint8_t s_queue_storage[4 * sizeof(uint32_t)];
static StaticEventGroup_t s_event;
static StaticSemaphore_t s_mutex;

static QueueHandle_t s_q;
static EventGroupHandle_t s_e;
static SemaphoreHandle_t s_m;

static void sender(void *arg)
{
    (void)arg;
    vTaskDelay(pdMS_TO_TICKS(2000));
    uint32_t value = 42;
    xQueueSend(s_q, &value, portMAX_DELAY);
}

static void receiver(void *arg)
{
    (void)arg;
    uint32_t value = 0;
    if (xQueueReceive(s_q, &value, portMAX_DELAY) == pdPASS) {
        k_printf("[freertos] received %u from queue\n", (unsigned)value);
    }
    vTaskDelete(NULL);
}

static void setter(void *arg)
{
    (void)arg;
    vTaskDelay(pdMS_TO_TICKS(2100));
    xEventGroupSetBits(s_e, 0x1);
    vTaskDelay(pdMS_TO_TICKS(50));
    xEventGroupSetBits(s_e, 0x2);
    vTaskDelete(NULL);
}

static void waiter(void *arg)
{
    (void)arg;
    EventBits_t bits = xEventGroupWaitBits(s_e, 0x3, pdTRUE, pdTRUE, portMAX_DELAY);
    k_printf("[freertos] event bits=0x%x\n", (unsigned)bits);
    vTaskDelete(NULL);
}

static void mutex_user(void *arg)
{
    (void)arg;
    vTaskDelay(pdMS_TO_TICKS(2300));
    if (xSemaphoreTake(s_m, portMAX_DELAY) == pdPASS) {
        k_printf("[freertos] mutex taken\n");
        xSemaphoreGive(s_m);
    }
    vTaskDelete(NULL);
}

void demo_freertos(void)
{
    s_q = xQueueCreateStatic(4, sizeof(uint32_t), s_queue_storage, &s_queue);
    s_e = xEventGroupCreateStatic(&s_event);
    s_m = xSemaphoreCreateMutexStatic(&s_mutex);
    /* FreeRTOS priorities run upwards, so a small number is a low priority.
     * The CPU-bound worker from lesson 1 sits at anvil level 6, which is
     * FreeRTOS priority configMAX_PRIORITIES - 7 (31 - 7 = 24) here; tasks
     * below it would never run. These share its level or sit just above. */
    xTaskCreateStatic(sender, "tx", DEMO_STACK_WORDS, NULL, configMAX_PRIORITIES - 7, s_stack_sender,
                      &s_tcb_sender);
    xTaskCreateStatic(receiver, "rx", DEMO_STACK_WORDS, NULL, configMAX_PRIORITIES - 5, s_stack_receiver,
                      &s_tcb_receiver);
    xTaskCreateStatic(setter, "setter", DEMO_STACK_WORDS, NULL, configMAX_PRIORITIES - 7, s_stack_setter,
                      &s_tcb_setter);
    xTaskCreateStatic(waiter, "waiter", DEMO_STACK_WORDS, NULL, configMAX_PRIORITIES - 5, s_stack_waiter,
                      &s_tcb_waiter);
    xTaskCreateStatic(mutex_user, "mutex", DEMO_STACK_WORDS, NULL, configMAX_PRIORITIES - 7, s_stack_mutex,
                      &s_tcb_mutex);
}
