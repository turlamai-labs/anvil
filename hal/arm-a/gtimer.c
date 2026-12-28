/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * The periodic tick of the unix profile, from the ARM generic timer.
 *
 * The counter runs at CNTFRQ, say 62.5 MHz; a tick of `hz` per second is
 * CNTFRQ / hz counter increments. The handler re-arms the comparator, so
 * the period is the same one every time and does not drift with the time
 * spent in the handler: the comparator is relative to "now", and the
 * remainder of the division is the only error, under one counter
 * increment per tick.
 */

#include <inttypes.h>

#include <hal/arm-a/arm-a.h>

#include <hal/hal.h>

void arm_a_timer_start(unsigned hz)
{
    uint32_t freq = arm_a_cntfrq();
    if (freq == 0u || hz == 0u || hz > freq) {
        hal_panic("generic timer: CNTFRQ=%" PRIu32 " cannot make %" PRIu32 " Hz",
                  freq, (uint32_t)hz);
    }
    arm_a_timer_enable(false);
    arm_a_timer_arm(freq / hz);
    arm_a_timer_enable(true);
}

/* Called from the timer interrupt handler; keeps the period. */
void arm_a_timer_rearm(unsigned hz)
{
    arm_a_timer_arm(arm_a_cntfrq() / hz);
}
