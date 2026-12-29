/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * The types every AUTOSAR module includes. Only what the OS needs.
 *
 * Wart reproduced: StatusType is an 8-bit value and the standard fixes
 * the names but not the numbers, so every vendor picks its own. The
 * numbers below are this port's; compare names, never values.
 */

#pragma once

#include <stdint.h>

typedef uint8_t StatusType;

#define E_OK 0u
#define E_OS_ID 10u               /* parameter out of range */
#define E_OS_VALUE 11u            /* value out of range for the object */
#define E_OS_STATE 12u            /* object in a state that forbids the call */
#define E_OS_LIMIT 13u            /* activation limit or resource nesting reached */
#define E_OS_NOFUNC 14u           /* alarm not in use where one must be */
#define E_OS_RESOURCE 15u         /* a resource is held while the call forbids it */
#define E_OS_ACCESS 16u           /* call not allowed for this caller or object */
#define E_OS_CALLLEVEL 17u        /* call from the wrong context (ISR vs task) */
#define E_OS_SPINLOCK 18u         /* a spinlock is held while the call forbids it */
#define E_OS_INTERFERENCE_DEADLOCK 19u /* spinlock already held on this core */
#define E_OS_NESTING_DEADLOCK 20u /* spinlock order violated */
#define E_OS_DISABLEDINT 21u      /* call would re-enable interrupts inside a suspend */

/* Application modes are chosen by the integrator; the OS only stores and
 * returns them. */
typedef uint8_t AppModeType;
