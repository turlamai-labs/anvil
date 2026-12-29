/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * Lesson 10: the same kernel through the AUTOSAR OS API.
 *
 * Everything below is written the way an AUTOSAR integrator writes it:
 * a configuration block that a generator would emit (object lists and
 * definitions), then task bodies with TASK(), an ISR with ISR(), and the
 * standard's services. rtos/compat/autosar/ turns each service into the anvil
 * primitive from lessons 1 to 8.
 *
 * The story: InitTask starts a one-shot alarm. That alarm activates
 * CyclicTask, which starts a periodic alarm that reactivates it every
 * 500 ticks. On its second run CyclicTask pends the board's interrupt,
 * whose handler sets an event for the extended WaiterTask. On its third
 * run it cancels the alarm and sets a second event. WaiterTask waits for
 * both, takes a resource and a spinlock, and terminates.
 *
 * Lines the smoke test asserts:
 *   [autosar ] init in mode 1
 *   [autosar ] cyclic 3
 *   [autosar ] event 0x2 from ISR
 *   [autosar ] event 0x1 from cyclic task
 *   [autosar ] resource released
 *   [autosar ] spinlock released
 */

#include <rtos/compat/autosar/Os.h>

#include <hal/hal.h>
#include <rtos/kernel/k_config.h>

#include <rtos/boards/stm32f4/board.h>
#include <rtos/examples/demos.h>

#define EV_GO 0x01u
#define EV_BUTTON 0x02u

/* -- configuration: what the generator writes --------------------------------- */

#define OS_TASK_LIST(X) X(InitTask) X(CyclicTask) X(WaiterTask)
#define OS_ALARM_LIST(X) X(AlarmStart) X(AlarmCyclic)
#define OS_RESOURCE_LIST(X) X(ResShared, 2)
#define OS_SPINLOCK_LIST(X) X(SpinDemo, 1)
#define OS_ISR_LIST(X) X(ButtonIsr, BOARD_BUTTON_IRQ)

/* name, priority (lower runs first), extended, autostart */
OS_TASK_DEF(InitTask, 5, false, true);
OS_TASK_DEF(CyclicTask, 3, false, false);
OS_TASK_DEF(WaiterTask, 4, true, true);

/* name, task, start, cycle, mode; the periodic alarm is started by code */
OS_ALARM_ACTIVATE_TASK(AlarmStart, OS_TASK(CyclicTask), OS_TICKS(2600), 0, OS_ALARM_NO_AUTOSTART);
OS_ALARM_ACTIVATE_TASK(AlarmCyclic, OS_TASK(CyclicTask), 0, 0, OS_ALARM_NO_AUTOSTART);

void ButtonIsr(void);

OS_DEFINE_RESOURCES(OS_RESOURCE_LIST);
OS_DEFINE_SPINLOCKS(OS_SPINLOCK_LIST);
OS_DEFINE_TASKS(OS_TASK_LIST);
OS_DEFINE_ALARMS(OS_ALARM_LIST);
OS_DEFINE_ISRS(OS_ISR_LIST);

/* -- code: what the application writes ---------------------------------------- */

static uint32_t s_cyclic_runs;

TASK(InitTask)
{
    k_printf("[autosar ] init in mode %u\n", (unsigned)GetActiveApplicationMode());
    (void)SetRelAlarm(OS_ALARM(AlarmStart), OS_TICKS(2600), 0);
    (void)TerminateTask();
}

TASK(CyclicTask)
{
    s_cyclic_runs++;
    k_printf("[autosar ] cyclic %u\n", (unsigned)s_cyclic_runs);
    switch (s_cyclic_runs) {
    case 1:
        (void)SetRelAlarm(OS_ALARM(AlarmCyclic), OS_TICKS(500), OS_TICKS(500));
        break;
    case 2:
        /* The button: pends the line the way a press would. */
        hal_irq_pend(BOARD_BUTTON_IRQ);
        break;
    default:
        (void)CancelAlarm(OS_ALARM(AlarmCyclic));
        (void)SetEvent(OS_TASK(WaiterTask), EV_GO);
        break;
    }
    (void)TerminateTask();
}

ISR(ButtonIsr)
{
    (void)SetEvent(OS_TASK(WaiterTask), EV_BUTTON);
}

TASK(WaiterTask)
{
    EventMaskType mask;
    (void)WaitEvent(EV_BUTTON);
    (void)GetEvent(OS_TASK(WaiterTask), &mask);
    k_printf("[autosar ] event 0x%x from ISR\n", (unsigned)mask);
    (void)ClearEvent(EV_BUTTON);

    (void)WaitEvent(EV_GO);
    k_printf("[autosar ] event 0x1 from cyclic task\n");
    (void)ClearEvent(EV_GO);

    (void)GetResource(OS_RESOURCE(ResShared));
    k_printf("[autosar ] resource held\n");
    (void)ReleaseResource(OS_RESOURCE(ResShared));
    k_printf("[autosar ] resource released\n");

    (void)GetSpinlock(OS_SPINLOCK(SpinDemo));
    (void)ReleaseSpinlock(OS_SPINLOCK(SpinDemo));
    k_printf("[autosar ] spinlock released\n");
    (void)TerminateTask();
}

__attribute__((noreturn)) void demo_autosar(void)
{
    /* Starts the scheduler; never returns. The other lessons have already
     * created their tasks by the time this runs. */
    StartOS(1);
}
