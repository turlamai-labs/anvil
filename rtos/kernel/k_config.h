/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * RTOS kernel configuration. Everything is static: no heap in the kernel.
 */

#pragma once

#define K_PRIO_LEVELS 32          /* priority 0 is the highest */
#define K_MAX_TASKS 32            /* including the timer and idle tasks */
#define K_TICK_HZ 1000           /* kernel tick frequency */
#define K_SLICE_TICKS 5          /* round-robin quantum among equal priorities */
#define K_IDLE_STACK_WORDS 128   /* idle task stack, in 32-bit words */
#define K_MIN_STACK_WORDS 64     /* k_task_create rejects smaller stacks */
#define K_TIMER_PRIO (K_PRIO_LEVELS - 2)   /* timer task: above the idle task only */
#define K_TIMER_STACK_WORDS 256  /* timer task stack, in 32-bit words */
