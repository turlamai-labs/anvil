/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * ARMv7-A implementation of the HAL. Exceptions report the faulting address
 * and stop; the kernel teaches how to handle them properly in later
 * milestones.
 */

#include <inttypes.h>

#include <hal/arm-a/arm-a.h>
#include <hal/gicv2.h>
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

static bool s_in_isr;

/* Generic timer line: keeps the period, then hands the tick to the kernel. */
static void timer_isr(void)
{
    arm_a_timer_rearm(hal_tick_hz());
    hal_tick_isr();
}

bool hal_in_isr(void)
{
    return s_in_isr;
}

/* External interrupt lines ----------------------------------------------- */

/* On a Cortex-A the interrupt controller is a board device: the board says
 * which one it has and where (hal_board_irq_init), and this file talks to
 * it through the GIC driver. */

void hal_irq_init(void)
{
    hal_board_irq_init();
    /* The board started the generic timer in hal_board_init; its line is
     * owned by the time base, exactly as SysTick is on Cortex-M. */
    hal_gic_attach(ARM_A_TIMER_IRQ, timer_isr);
}

void hal_irq_attach(unsigned irq, void (*handler)(void))
{
    hal_gic_attach(irq, handler);
}

void hal_irq_pend(unsigned irq)
{
    hal_gic_pend(irq);
}

void hal_wait_for_interrupt(void)
{
    arm_a_wfi();
}

/* The IRQ vector lands here with the CPU's IRQ line masked. */
void hal_irq_isr(void)
{
    s_in_isr = true;
    hal_gic_dispatch();
    s_in_isr = false;
}

static void fault(const char *kind, uint32_t lr, uint32_t spsr)
{
    hal_panic("%s: lr=%#" PRIx32 " spsr=%#" PRIx32, kind, lr, spsr);
}

/* Short-descriptor fault status, the four kinds this port's table can
 * produce (ARMv7-A B3.12.6, DFSR/IFSR bits [3:0] and [10]). */
static const char *fsr_kind(uint32_t fsr, bool write)
{
    switch (fsr & 0xFu) {
    case 0x5u:
        return "section translation fault";
    case 0x7u:
        return "page translation fault";
    case 0xDu:
        return "section permission fault";
    case 0xFu:
        return "page permission fault";
    default:
        return write ? "external abort" : "abort";
    }
}

static void abort_fault(const char *kind, uint32_t lr, uint32_t far, uint32_t fsr, bool write)
{
    hal_panic("%s: pc=%#" PRIx32 " far=%#" PRIx32 " %s%s", kind, lr, far,
              fsr_kind(fsr, write), write ? " on write" : "");
}

void hal_exc_undef(uint32_t lr, uint32_t spsr)
{
    fault("undefined instruction", lr, spsr);
}

void hal_exc_pabt(uint32_t lr, uint32_t spsr)
{
    (void)spsr;
    abort_fault("prefetch abort", lr, arm_a_ifar(), arm_a_ifsr(), false);
}

void hal_exc_dabt(uint32_t lr, uint32_t spsr)
{
    (void)spsr;
    uint32_t fsr = arm_a_dfsr();
    abort_fault("data abort", lr, arm_a_dfar(), fsr, (fsr & (1u << 11)) != 0u);
}

/* The vectors pass (lr, spsr) in r0/r1; the HAL contract is void(void). */
__attribute__((weak)) void hal_svc_isr(void)
{
}

__attribute__((weak)) void hal_fiq_isr(void)
{
}
