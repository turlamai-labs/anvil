/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * AUTOSAR OS (ISO 17356-3 / OSEK with the AUTOSAR extensions) on top of
 * the anvil RTOS kernel. Like rtos/compat/freertos, this is a place where
 * history is welcome: every wart is explained next to the code that
 * reproduces it and listed in docs/HISTORY.md.
 *
 * What an AUTOSAR OS is, in the fewest words: tasks are declared, not
 * created; a task runs once per activation; a basic task runs to
 * completion, an extended task may wait for events; shared data is
 * protected by resources with a priority ceiling; alarms on a counter
 * activate tasks or set events. Everything is static. Nothing here needs
 * a heap, which is why this layer is smaller than the FreeRTOS one.
 *
 * Configuration is written the way a generator would write it: lists of
 * objects expanded with X macros (OS_DEFINE_TASKS, OS_DEFINE_RESOURCES,
 * OS_DEFINE_ALARMS, OS_DEFINE_SPINLOCKS, OS_DEFINE_ISRS) in the
 * application's configuration file. rtos/examples/demo_autosar.c is a
 * complete one.
 */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <rtos/compat/autosar/Std_Types.h>
#include <rtos/kernel/k_config.h>
#include <rtos/kernel/k_event.h>
#include <rtos/kernel/k_mutex.h>
#include <rtos/kernel/k_task.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Stack for every task, in 32-bit words. The generator would size each
 * one; one size keeps the list short. */
#define OS_STACK_WORDS 256
#define OS_MAX_RESOURCE_NESTING 8

/* -- tasks ------------------------------------------------------------------- */

/* Lower number is higher priority, as in the kernel and as in the
 * standard. FreeRTOS is the one that counts the other way. */
typedef struct Os_TaskControl Os_TaskControlType;
typedef Os_TaskControlType *TaskType;
typedef Os_TaskControlType **TaskRefType;

typedef uint8_t TaskStateType;
#define SUSPENDED 0u
#define READY 1u
#define RUNNING 2u
#define WAITING 3u
typedef TaskStateType *TaskStateRefType;

typedef struct Os_TaskControl {
    const char *name;
    uint8_t prio;
    bool extended;      /* extended tasks may call WaitEvent */
    bool autostart;
    void (*entry)(void);
    uint32_t *stack;
    size_t stack_words;
    k_event events;     /* one event group per extended task */
    volatile TaskStateType state;
    k_task *handle;     /* the kernel task of the current activation */
    uint8_t held[OS_MAX_RESOURCE_NESTING]; /* resources held, innermost last */
    uint8_t held_count;
    uint8_t spinlock_order; /* highest spinlock order held; 0 = none */
} Os_TaskControlType;

/* Declares a task's control block and stack and its body, which TASK()
 * defines later in the same file. */
#define OS_TASK_DEF(t_, prio_, extended_, autostart_)                                   \
    static void t_##_body(void);                                                        \
    static uint32_t t_##_stack[OS_STACK_WORDS];                                         \
    static Os_TaskControlType t_##_cb = {                                               \
        .name = #t_, .prio = (prio_), .extended = (extended_),                          \
        .autostart = (autostart_), .entry = t_##_body, .stack = t_##_stack,             \
        .stack_words = OS_STACK_WORDS, .state = SUSPENDED}

#define TASK(t_) static void t_##_body(void)
#define OS_TASK(t_) (&t_##_cb)

#define OS_TASK_TABLE_ENTRY(t_) OS_TASK(t_),
/* list is an X macro taking the bare task name: OS_DEFINE_TASKS(X). */
#define OS_DEFINE_TASKS(list)                                                          \
    Os_TaskControlType *const os_task_table[] = { list(OS_TASK_TABLE_ENTRY) NULL };

extern Os_TaskControlType *const os_task_table[];

StatusType ActivateTask(TaskType id);
StatusType TerminateTask(void);
StatusType ChainTask(TaskType id);
StatusType Schedule(void);
StatusType GetTaskID(TaskRefType id);
StatusType GetTaskState(TaskType id, TaskStateRefType state);

/* -- events ------------------------------------------------------------------- */

/* Bit 31 is reserved by the standard; use bits 0 to 30. */
typedef uint32_t EventMaskType;
typedef EventMaskType *EventMaskRefType;

StatusType SetEvent(TaskType id, EventMaskType mask);
StatusType ClearEvent(EventMaskType mask);
StatusType GetEvent(TaskType id, EventMaskRefType mask);
StatusType WaitEvent(EventMaskType mask);

/* -- resources ---------------------------------------------------------------- */

typedef uint8_t ResourceType;
typedef struct {
    k_mutex mutex;
    uint8_t ceiling;    /* priority the holder runs at while owning it */
    const char *name;
} Os_ResourceControlType;

#define OS_RESOURCE_ENUM_ENTRY(r_, ceiling_) OS_RES_##r_,
#define OS_RESOURCE_TABLE_ENTRY(r_, ceiling_) { .ceiling = (ceiling_), .name = #r_ },
/* list is an X macro taking (name, ceiling): OS_DEFINE_RESOURCES(X). */
#define OS_DEFINE_RESOURCES(list)                                                     \
    enum { list(OS_RESOURCE_ENUM_ENTRY) OS_RESOURCE_COUNT };                           \
    Os_ResourceControlType os_resources[OS_RESOURCE_COUNT] = { list(OS_RESOURCE_TABLE_ENTRY) }; \
    const ResourceType os_resource_count = (ResourceType)OS_RESOURCE_COUNT;
#define OS_RESOURCE(r_) ((ResourceType)(OS_RES_##r_))

extern Os_ResourceControlType os_resources[];
extern const ResourceType os_resource_count;

StatusType GetResource(ResourceType id);
StatusType ReleaseResource(ResourceType id);

/* -- counters and alarms ------------------------------------------------------ */

typedef uint8_t CounterType;
#define SystemTimer 0u
typedef uint32_t TickType;   /* counter ticks, the kernel tick here */

typedef struct Os_AlarmControl Os_AlarmControlType;
typedef Os_AlarmControlType *AlarmType;
typedef struct Os_AlarmControl {
    uint32_t start;   /* tick of the next expiry */
    uint32_t cycle;   /* 0: single shot */
    bool active;
    uint8_t action;
    TaskType task;
    EventMaskType mask;
    void (*callback)(void);
    bool autostart;
    uint32_t autostart_start;
    uint32_t autostart_cycle;
    AppModeType autostart_mode;
} Os_AlarmControlType;

#define OS_ALARM_ACTION_ACTIVATE 0u
#define OS_ALARM_ACTION_SETEVENT 1u
#define OS_ALARM_ACTION_CALLBACK 2u

#define OS_ALARM_NO_AUTOSTART 0u
#define OS_ALARM_DEF(a_, action_, task_, ev_, fn_, start_, cycle_, mode_)      \
    static Os_AlarmControlType a_##_alarm = {                                           \
        .action = (action_), .task = (task_), .mask = (ev_), .callback = (fn_),       \
        .autostart = ((mode_) != 0u), .autostart_start = (start_),                     \
        .autostart_cycle = (cycle_), .autostart_mode = (mode_) }
#define OS_ALARM(a_) (&a_##_alarm)

#define OS_ALARM_ACTIVATE_TASK(name, task_id, s, c, mode) \
    OS_ALARM_DEF(name, OS_ALARM_ACTION_ACTIVATE, task_id, 0u, NULL, s, c, mode)
#define OS_ALARM_SET_EVENT(name, task_id, ev, s, c, mode) \
    OS_ALARM_DEF(name, OS_ALARM_ACTION_SETEVENT, task_id, ev, NULL, s, c, mode)
#define OS_ALARM_CALLBACK(name, fn, s, c, mode) \
    OS_ALARM_DEF(name, OS_ALARM_ACTION_CALLBACK, NULL, 0u, fn, s, c, mode)

#define OS_ALARM_TABLE_ENTRY(a_) OS_ALARM(a_),
/* list is an X macro taking the bare alarm name: OS_DEFINE_ALARMS(X). */
#define OS_DEFINE_ALARMS(list)                                                        \
    Os_AlarmControlType *const os_alarm_table[] = { list(OS_ALARM_TABLE_ENTRY) NULL };

extern Os_AlarmControlType *const os_alarm_table[];

StatusType SetRelAlarm(AlarmType id, TickType increment, TickType cycle);
StatusType SetAbsAlarm(AlarmType id, TickType start, TickType cycle);
StatusType CancelAlarm(AlarmType id);
StatusType GetAlarm(AlarmType id, TickType *ticks);
StatusType IncrementCounter(CounterType id);
StatusType GetCounterValue(CounterType id, TickType *value);
StatusType GetElapsedValue(CounterType id, TickType *value, TickType *elapsed);

/* -- spinlocks ---------------------------------------------------------------- */

typedef uint8_t SpinlockIdType;
typedef struct {
    volatile uint8_t taken;
    uint8_t order;     /* locks must be taken in rising order */
    const char *name;
} Os_SpinlockControlType;

#define OS_SPINLOCK_ENUM_ENTRY(s_, order_) OS_SPIN_##s_,
#define OS_SPINLOCK_TABLE_ENTRY(s_, order_) { .order = (order_), .name = #s_ },
/* list is an X macro taking (name, order): OS_DEFINE_SPINLOCKS(X). */
#define OS_DEFINE_SPINLOCKS(list)                                                     \
    enum { list(OS_SPINLOCK_ENUM_ENTRY) OS_SPINLOCK_COUNT };                          \
    Os_SpinlockControlType os_spinlocks[OS_SPINLOCK_COUNT] = { list(OS_SPINLOCK_TABLE_ENTRY) }; \
    const SpinlockIdType os_spinlock_count = (SpinlockIdType)OS_SPINLOCK_COUNT;
#define OS_SPINLOCK(s_) ((SpinlockIdType)(OS_SPIN_##s_))

extern Os_SpinlockControlType os_spinlocks[];
extern const SpinlockIdType os_spinlock_count;

typedef uint8_t TryToGetSpinlockType;
#define SPINLOCK_SUCCESS 0u
#define SPINLOCK_NOT_SUCCESS 1u

StatusType GetSpinlock(SpinlockIdType id);
StatusType ReleaseSpinlock(SpinlockIdType id);
StatusType TryToGetSpinlock(SpinlockIdType id, TryToGetSpinlockType *success);

/* -- interrupts --------------------------------------------------------------- */

typedef struct {
    uint8_t irq;
    void (*handler)(void);
} Os_IsrConfigType;

/* A category 2 interrupt handler: may use every OS service allowed at
 * interrupt level. The body is written as ISR(name) { ... } and bound to
 * its line by OS_DEFINE_ISRS. */
#define ISR(i_) void i_(void)
#define OS_ISR_TABLE_ENTRY(i_, irq_) { .irq = (irq_), .handler = i_ },
/* list is an X macro taking (name, irq): OS_DEFINE_ISRS(X). */
#define OS_DEFINE_ISRS(list)                                                          \
    const Os_IsrConfigType os_isr_table[] = { list(OS_ISR_TABLE_ENTRY) { 0, NULL } };

extern const Os_IsrConfigType os_isr_table[];

void DisableAllInterrupts(void);
void EnableAllInterrupts(void);
void SuspendAllInterrupts(void);
void ResumeAllInterrupts(void);
void SuspendOSInterrupts(void);
void ResumeOSInterrupts(void);

/* -- start, shutdown, hooks ---------------------------------------------------- */

/* The generator enables these in Os_Cfg; a port that does not define
 * them calls nothing. */
#ifndef OS_USE_STARTUP_HOOK
#define OS_USE_STARTUP_HOOK 0
#endif
#ifndef OS_USE_SHUTDOWN_HOOK
#define OS_USE_SHUTDOWN_HOOK 0
#endif
#ifndef OS_USE_ERROR_HOOK
#define OS_USE_ERROR_HOOK 0
#endif

void StartupHook(void);
void ShutdownHook(StatusType error);
void ErrorHook(StatusType error);

/* Hooks that the standard defines for every task switch. This kernel has
 * no switch hook, so they are not called; see docs/HISTORY.md. */
#define PreTaskHook() ((void)0)
#define PostTaskHook() ((void)0)

/* StartOS never returns: the scheduler runs until ShutdownOS. */
__attribute__((noreturn)) void StartOS(AppModeType mode);
__attribute__((noreturn)) void ShutdownOS(StatusType error);
AppModeType GetActiveApplicationMode(void);
/* Ticks in ms milliseconds; a constant expression, so it can be used in
 * the configuration block. */
#define OS_TICKS(ms) ((TickType)(((uint64_t)(ms) * K_TICK_HZ) / 1000u))

#ifdef __cplusplus
}
#endif
