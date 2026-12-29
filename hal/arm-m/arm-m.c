/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * ARMv7-M implementation of the HAL: interrupts, SysTick as the kernel tick
 * and as the one-shot of a tickless sleep, context switch request, time.
 */

#include <inttypes.h>

#include <hal/arm-m/arm-m.h>
#include <hal/hal.h>

static volatile uint32_t s_millis;
static uint32_t s_millis_per_tick;
static uint32_t s_tick_cycles;   /* CPU cycles in one kernel tick */
static uint32_t s_sleep_ticks;   /* ticks the one-shot was loaded with; 0 while the periodic tick runs */
static uint32_t s_sleep_max;     /* longest sleep SysTick can time: 24-bit reload */
static bool s_short_period;      /* the running period is the fraction left after an early wake */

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

/* Loads SysTick with a period in CPU cycles and starts it. */
static void systick_start(uint32_t cycles)
{
    ARM_M_SYST_RVR = cycles - 1u;
    ARM_M_SYST_CVR = 0;
    ARM_M_SYST_CSR = ARM_M_SYST_ENABLE | ARM_M_SYST_TICKINT | ARM_M_SYST_CLKSOURCE;
}

/* Starts SysTick as the kernel tick. Called from hal_board_init(). */
void hal_time_init(uint32_t cpu_hz, uint32_t tick_hz)
{
    s_millis_per_tick = 1000u / tick_hz;
    s_tick_cycles = cpu_hz / tick_hz;
    s_sleep_max = 0xFFFFFFu / s_tick_cycles;
    systick_start(s_tick_cycles);
}

/* SysTick vector: owns the time base, then hands the tick to the kernel. */
void hal_systick_isr(void)
{
    if (s_short_period) {
        /* First period after an early wake: back to the full period. */
        s_short_period = false;
        ARM_M_SYST_RVR = s_tick_cycles - 1u;
    }
    s_millis += s_millis_per_tick;
    hal_tick_isr();
}

/* The sleep is one SysTick reload: the counter is stopped, loaded with the
 * whole sleep and started again. The deadline is the one interrupt the
 * sleep produces; any other interrupt ends it early.
 *
 * QEMU note: its SysTick model raises the exception one cycle after every
 * start that writes CVR, which silicon never does (the first period is the
 * full reload value). That one extra tick per stop is left alone: the
 * kernel handles it like any tick, so time under QEMU runs at most one
 * tick fast per idle stop. */
bool hal_tick_sleep(uint32_t ticks)
{
    if (ARM_M_SCB_ICSR & ARM_M_ICSR_PENDSTSET) {
        /* A tick fired just before the kernel masked interrupts: let it run. */
        s_sleep_ticks = 0;
        return false;
    }
    ARM_M_SYST_CSR = 0;   /* stop: the one-shot below starts from a known value */
    if (ticks == 0u || ticks > s_sleep_max) {
        ticks = s_sleep_max;
    }
    s_sleep_ticks = ticks;
    systick_start(ticks * s_tick_cycles);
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
    ARM_M_SYST_CSR = 0;
    if (ARM_M_SCB_ICSR & ARM_M_ICSR_PENDSTSET) {
        /* The one-shot fired while interrupts were masked: exactly the
         * loaded number of ticks passed. Drop the pending exception; the
         * kernel is told about the ticks directly. */
        ARM_M_SCB_ICSR = ARM_M_ICSR_PENDSTCLR;
        elapsed = ticks;
        systick_start(s_tick_cycles);
    } else {
        /* Woken by something else before the deadline: the cycles counted
         * so far are whole ticks plus a fraction. The fraction becomes the
         * first, shorter period of the restarted tick, so no time is lost. */
        uint32_t cycles = ARM_M_SYST_RVR - ARM_M_SYST_CVR;
        elapsed = cycles / s_tick_cycles;
        uint32_t rest = cycles % s_tick_cycles;
        if (rest < 2u) {
            systick_start(s_tick_cycles);
        } else {
            s_short_period = true;
            systick_start(rest);
        }
    }
    s_sleep_ticks = 0;
    s_millis += elapsed * s_millis_per_tick;
    return elapsed;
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
