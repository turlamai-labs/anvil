/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * Shared between the os_*.c files; not part of the application API.
 */

#pragma once

#include <rtos/compat/autosar/Os.h>

/* Returns `s` and, when the configuration asks for it and `s` is an
 * error, calls ErrorHook. The standard has the generated wrappers do
 * this so the hook can learn which service failed; this port stores the
 * failing service in os_error_service instead. */
extern uint32_t os_error_service;
StatusType os_error(StatusType s);

/* The AUTOSAR task whose activation is running, or NULL outside one. */
Os_TaskControlType *os_current_task(void);

void os_tasks_autostart(AppModeType mode);
void os_alarms_autostart(AppModeType mode);
void os_alarm_tick(uint32_t ticks);
uint32_t os_alarm_next(void);
