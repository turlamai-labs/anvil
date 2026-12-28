/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * ARMv7-M implementation of the HAL: interrupts, SysTick tick source,
 * context switch request, time.
 */

#include <inttypes.h>

#include <hal/arm-m/arm-m.h>
#include <hal/hal.h>

static volatile uint32_t s_millis;
static uint32_t s_millis_per_tick;

bool hal_irq_enabled(void)
{
    return arm_m_primask() == 0;
}

void hal_irq_enable(void)
{
    arm_m_irq_enable();
}

void hal_irq_disable(void)
{
    arm_m_irq_disable();
}

bool hal_critical_enter(void)
{
    uint32_t prev = arm_m_primask();
    arm_m_irq_disable();
    return prev == 0;
}

void hal_critical_exit(bool prev)
{
    if (prev) {
        arm_m_irq_enable();
    }
}

void hal_context_switch(void)
{
    arm_m_pendsv_request();
}

void hal_wait_for_interrupt(void)
{
    arm_m_wfi();
}

uint32_t hal_millis(void)
{
    return s_millis;
}

/* Starts SysTick as the kernel tick. Called from hal_board_init(). */
void hal_time_init(uint32_t cpu_hz, uint32_t tick_hz)
{
    s_millis_per_tick = 1000u / tick_hz;
    ARM_M_SYST_RVR = cpu_hz / tick_hz - 1u;
    ARM_M_SYST_CVR = 0;
    ARM_M_SYST_CSR = ARM_M_SYST_ENABLE | ARM_M_SYST_TICKINT | ARM_M_SYST_CLKSOURCE;
}

/* SysTick vector: owns the time base, then hands the tick to the kernel. */
void hal_systick_isr(void)
{
    s_millis += s_millis_per_tick;
    hal_tick_isr();
}

bool hal_in_isr(void)
{
    return arm_m_ipsr() != 0;
}

/* PendSV and SysTick get the lowest and second-lowest priority so that any
 * peripheral interrupt pre-empts them and a give from an ISR takes effect
 * as soon as the ISR returns. */
void hal_irq_init(void)
{
    ARM_M_SCB_SHPR3 = (0xFFu << 16) | (0xE0u << 24);   /* PendSV = 0xFF, SysTick = 0xE0 */
}

static void (*s_handlers[ARM_M_IRQ_COUNT])(void);

void hal_irq_attach(unsigned irq, void (*handler)(void))
{
    if (irq >= ARM_M_IRQ_COUNT || handler == NULL) {
        hal_panic("hal_irq_attach: bad irq %u", irq);
    }
    s_handlers[irq] = handler;
    ARM_M_NVIC_IPR(irq) = 0xC0u;   /* all lines above PendSV and SysTick */
    ARM_M_NVIC_ISER(irq / 32) = 1u << (irq % 32);
}

void hal_irq_pend(unsigned irq)
{
    if (irq >= ARM_M_IRQ_COUNT) {
        hal_panic("hal_irq_pend: bad irq %u", irq);
    }
    ARM_M_NVIC_ISPR(irq / 32) = 1u << (irq % 32);
}

/* Shared external interrupt entry: ICSR.VECTACTIVE is the exception number,
 * 16 + irq for external lines. */
/* Shared external interrupt entry: ICSR.VECTACTIVE is the exception number,
 * 16 + irq for external lines. PendSV and SysTick have their own vectors and
 * never reach this function. */
void hal_irq_isr(void)
{
    unsigned irq = (ARM_M_SCB_ICSR & ARM_M_ICSR_VECTACTIVE_MASK) - 16u;
    if (irq >= ARM_M_IRQ_COUNT || s_handlers[irq] == NULL) {
        hal_panic("unhandled interrupt %u", irq);
    }
    s_handlers[irq]();
}

__attribute__((weak)) void hal_tick_isr(void)
{
}
