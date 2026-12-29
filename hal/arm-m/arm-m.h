/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * ARMv7-M core primitives: interrupt masking, barriers, SysTick, System
 * Control Block. Only hal/arm-m and boards/ may include this header.
 */

#pragma once

#include <stdbool.h>
#include <stdint.h>

/* System Control Block (0xE000ED00) */
#define ARM_M_SCB_BASE 0xE000ED00u
#define ARM_M_SCB_CPUID (*(volatile uint32_t *)(ARM_M_SCB_BASE + 0x000u))
#define ARM_M_SCB_ICSR (*(volatile uint32_t *)(ARM_M_SCB_BASE + 0x004u))
#define ARM_M_SCB_VTOR (*(volatile uint32_t *)(ARM_M_SCB_BASE + 0x008u))
#define ARM_M_SCB_SHPR3 (*(volatile uint32_t *)(ARM_M_SCB_BASE + 0x020u))
#define ARM_M_SCB_CPACR (*(volatile uint32_t *)(ARM_M_SCB_BASE + 0x088u))

#define ARM_M_ICSR_PENDSVSET (1u << 28)
#define ARM_M_ICSR_PENDSTSET (1u << 26)
#define ARM_M_ICSR_PENDSTCLR (1u << 25)
#define ARM_M_ICSR_VECTACTIVE_MASK 0x1FFu

/* Nested Vectored Interrupt Controller (0xE000E100) */
#define ARM_M_NVIC_BASE 0xE000E100u
#define ARM_M_NVIC_ISER(i) (*(volatile uint32_t *)(ARM_M_NVIC_BASE + 0x000u + 4u * (i)))
#define ARM_M_NVIC_ICER(i) (*(volatile uint32_t *)(ARM_M_NVIC_BASE + 0x080u + 4u * (i)))
#define ARM_M_NVIC_ISPR(i) (*(volatile uint32_t *)(ARM_M_NVIC_BASE + 0x100u + 4u * (i)))
#define ARM_M_NVIC_ICPR(i) (*(volatile uint32_t *)(ARM_M_NVIC_BASE + 0x180u + 4u * (i)))
#define ARM_M_NVIC_IABR(i) (*(volatile uint32_t *)(ARM_M_NVIC_BASE + 0x200u + 4u * (i)))
#define ARM_M_NVIC_IPR(i) (*(volatile uint8_t *)(ARM_M_NVIC_BASE + 0x400u + (i)))

/* External lines the vector table covers (STM32F405: 82). */
#define ARM_M_IRQ_COUNT 82

/* SysTick */
#define ARM_M_SYST_BASE 0xE000E010u
#define ARM_M_SYST_CSR (*(volatile uint32_t *)(ARM_M_SYST_BASE + 0x000u))
#define ARM_M_SYST_RVR (*(volatile uint32_t *)(ARM_M_SYST_BASE + 0x004u))
#define ARM_M_SYST_CVR (*(volatile uint32_t *)(ARM_M_SYST_BASE + 0x008u))

#define ARM_M_SYST_ENABLE (1u << 0)
#define ARM_M_SYST_TICKINT (1u << 1)
#define ARM_M_SYST_CLKSOURCE (1u << 2)

static inline void arm_m_irq_disable(void)
{
    __asm volatile("cpsid i" ::: "memory");
}

static inline void arm_m_irq_enable(void)
{
    /* ISB so the unmasked exception is taken before the next instruction
     * rather than at some later block boundary. */
    __asm volatile("cpsie i; isb 0xF" ::: "memory");
}

static inline uint32_t arm_m_primask(void)
{
    uint32_t r;
    __asm volatile("mrs %0, primask" : "=r"(r));
    return r;
}

static inline void arm_m_primask_set(uint32_t v)
{
    __asm volatile("msr primask, %0" ::"r"(v) : "memory");
}

static inline void arm_m_dsb(void)
{
    __asm volatile("dsb 0xF" ::: "memory");
}

static inline void arm_m_isb(void)
{
    __asm volatile("isb 0xF" ::: "memory");
}

static inline void arm_m_wfi(void)
{
    __asm volatile("wfi" ::: "memory");
}

static inline void arm_m_pendsv_request(void)
{
    ARM_M_SCB_ICSR = ARM_M_ICSR_PENDSVSET;
}

/* Exception number: 0 in thread mode, 1..15 for system exceptions, 16+
 * for external interrupt lines. */
static inline uint32_t arm_m_ipsr(void)
{
    uint32_t r;
    __asm volatile("mrs %0, ipsr" : "=r"(r));
    return r;
}

/* Enable access to CP10/CP11 (FPU). Must run before any FP instruction. */
static inline void arm_m_fpu_enable(void)
{
    ARM_M_SCB_CPACR |= (0xFu << 20);
    arm_m_dsb();
    arm_m_isb();
}

/* Starts SysTick as the kernel tick. Implemented in arm-m.c. */
void hal_time_init(uint32_t cpu_hz, uint32_t tick_hz);
