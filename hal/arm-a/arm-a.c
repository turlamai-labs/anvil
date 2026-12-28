/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * ARMv7-A implementation of the HAL. Exceptions print the faulting state and
 * stop; the kernel teaches how to handle them properly in later milestones.
 */

#include <inttypes.h>

#include <hal/arm-a/arm-a.h>
#include <hal/hal.h>

bool hal_irq_enabled(void)
{
    return (arm_a_cpsr() & (1u << 7)) == 0;
}

void hal_irq_enable(void)
{
    arm_a_irq_enable();
}

void hal_irq_disable(void)
{
    arm_a_irq_disable();
}

bool hal_critical_enter(void)
{
    bool prev = hal_irq_enabled();
    arm_a_irq_disable();
    return prev;
}

void hal_critical_exit(bool prev)
{
    if (prev) {
        arm_a_irq_enable();
    }
}

void hal_context_switch(void)
{
    /* The unix profile has no task context switch yet (M4 introduces
     * kernel threads). Nothing to request. */
}

bool hal_in_isr(void)
{
    /* Interrupt masking is the only mode the unix profile knows until the
     * GIC driver arrives (M2); report thread mode. */
    return false;
}

/* No interrupt controller driver yet; the GICv2 driver in M2 replaces these. */
void hal_irq_init(void)
{
}

void hal_irq_attach(unsigned irq, void (*handler)(void))
{
    (void)irq;
    (void)handler;
    hal_panic("hal_irq_attach: no interrupt controller driver yet");
}

void hal_irq_pend(unsigned irq)
{
    (void)irq;
    hal_panic("hal_irq_pend: no interrupt controller driver yet");
}

void hal_wait_for_interrupt(void)
{
    arm_a_wfi();
}

static void fault(const char *kind, uint32_t lr, uint32_t spsr)
{
    hal_panic("%s: lr=%#" PRIx32 " spsr=%#" PRIx32, kind, lr, spsr);
}

void hal_exc_undef(uint32_t lr, uint32_t spsr)
{
    fault("undefined instruction", lr, spsr);
}

void hal_exc_pabt(uint32_t lr, uint32_t spsr)
{
    fault("prefetch abort", lr, spsr);
}

void hal_exc_dabt(uint32_t lr, uint32_t spsr)
{
    fault("data abort", lr, spsr);
}

/* The vectors pass (lr, spsr) in r0/r1; the HAL contract is void(void), the
 * board's interrupt controller driver may read them through its own asm. */
__attribute__((weak)) void hal_irq_isr(void)
{
}

__attribute__((weak)) void hal_svc_isr(void)
{
}

__attribute__((weak)) void hal_fiq_isr(void)
{
}
