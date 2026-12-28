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
#define ARM_M_SCB_ICSR (*(volatile uint32_t *)(ARM_M_SCB_BASE + 0x004u))
#define ARM_M_SCB_VTOR (*(volatile uint32_t *)(ARM_M_SCB_BASE + 0x008u))
#define ARM_M_SCB_CPACR (*(volatile uint32_t *)(ARM_M_SCB_BASE + 0x088u))

#define ARM_M_ICSR_PENDSVSET (1u << 28)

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
    __asm volatile("cpsie i" ::: "memory");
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

/* Enable access to CP10/CP11 (FPU). Must run before any FP instruction. */
static inline void arm_m_fpu_enable(void)
{
    ARM_M_SCB_CPACR |= (0xFu << 20);
    arm_m_dsb();
    arm_m_isb();
}

/* Starts SysTick as the kernel tick. Implemented in arm-m.c. */
void hal_time_init(uint32_t cpu_hz, uint32_t tick_hz);
