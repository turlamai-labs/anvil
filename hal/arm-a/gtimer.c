/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * The kernel tick of the unix profile and the one-shot of a tickless
 * sleep, both from the ARM virtual timer.
 *
 * The counter runs at CNTFRQ, say 62.5 MHz; a tick of `hz` per second is
 * CNTFRQ / hz counter increments. The handler re-arms the comparator, so
 * the period is the same one every time and does not drift with the
 * time spent in the handler: the comparator is relative to "now", and
 * the remainder of the division is the only error, under one counter
 * increment per tick.
 *
 * A tickless sleep (hal_tick_sleep, from the kernel's idle loop with
 * interrupts masked) loads the whole sleep into the timer's value
 * register and stops nothing else: the timer is the one interrupt the
 * sleep produces, and any other interrupt ends it early. The value
 * register is 32 bits signed, so one sleep covers at most 2^31 counter
 * increments; the kernel asks again after that. On wake the counter
 * says how many ticks passed; the fraction of a tick that remains is
 * loaded as the first, shorter period of the restarted tick. The
 * interrupt of the one-shot is latched in the controller (the line is
 * edge-triggered) and the handler takes it through
 * arm_a_timer_take_oneshot without counting a tick.
 */

#include <inttypes.h>

#include <hal/arm-a/arm-a.h>

#include <hal/hal.h>

#define TIMER_ISTATUS (1u << 2)

static uint32_t s_increments;      /* counter increments in one kernel tick */
static uint32_t s_sleep_ticks;     /* ticks the one-shot was loaded with; 0 while the tick runs */
static uint64_t s_sleep_start;     /* the counter when the one-shot was loaded */
static bool s_oneshot_latched;     /* the one-shot's interrupt is pending, not yet acknowledged */

void arm_a_timer_start(unsigned hz)
{
    uint32_t freq = arm_a_cntfrq();
    if (freq == 0u || hz == 0u || hz > freq) {
        hal_panic("generic timer: CNTFRQ=%" PRIu32 " cannot make %" PRIu32 " Hz",
                  freq, (uint32_t)hz);
    }
    s_increments = freq / hz;
    arm_a_timer_enable(false);
    arm_a_timer_arm(s_increments);
    arm_a_timer_enable(true);
}

/* Called from the timer interrupt handler; keeps the period. */
void arm_a_timer_rearm(unsigned hz)
{
    (void)hz;
    arm_a_timer_arm(s_increments);
}

bool hal_tick_sleep(uint32_t ticks)
{
    if (arm_a_timer_status() & TIMER_ISTATUS) {
        /* The tick fired just before the kernel masked interrupts: its
         * interrupt is pending and will run; nothing is stopped. */
        s_sleep_ticks = 0;
        return false;
    }
    uint32_t max_ticks = (0x7FFFFFFFu / s_increments);
    if (ticks == 0u || ticks > max_ticks) {
        ticks = max_ticks;
    }
    s_sleep_ticks = ticks;
    s_sleep_start = arm_a_cntvct();
    arm_a_timer_enable(false);
    arm_a_timer_arm(ticks * s_increments);
    arm_a_timer_enable(true);
    hal_board_sleep();
    return true;
}

uint32_t hal_tick_wake(void)
{
    hal_board_wake();
    if (s_sleep_ticks == 0u) {
        return 0;
    }
    uint32_t ticks = s_sleep_ticks;
    uint32_t elapsed;
    uint32_t rest = 0;
    /* The status is read before the timer is disabled: a disabled timer
     * reports no condition, whether or not its deadline passed. */
    bool fired = (arm_a_timer_status() & TIMER_ISTATUS) != 0u;
    arm_a_timer_enable(false);
    if (fired) {
        /* The one-shot fired while interrupts were masked: exactly the
         * loaded number of ticks passed. The timer line is
         * edge-triggered, so its interrupt is latched in the controller
         * and will be taken when the kernel lets interrupts in; the
         * handler acknowledges it without counting a tick. */
        elapsed = ticks;
        s_oneshot_latched = true;
    } else {
        /* Woken by something else before the deadline: the counter says
         * how far the sleep got. The fraction of a tick that remains is
         * the first period of the restarted tick, so no time is lost. */
        uint64_t gone = arm_a_cntvct() - s_sleep_start;
        elapsed = (uint32_t)(gone / s_increments);
        rest = (uint32_t)(gone % s_increments);
    }
    s_sleep_ticks = 0;
    arm_a_timer_arm(rest >= 2u ? s_increments - rest : s_increments);
    arm_a_timer_enable(true);
    return elapsed;
}

bool arm_a_timer_take_oneshot(void)
{
    bool latched = s_oneshot_latched;
    s_oneshot_latched = false;
    return latched;
}
