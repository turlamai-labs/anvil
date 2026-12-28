/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * ARMv7-A core primitives for the Cortex-A7 port. Only hal/arm-a and boards/
 * may include this header.
 */

#pragma once

#include <stdbool.h>
#include <stdint.h>

static inline uint32_t arm_a_midr(void)
{
    uint32_t r;
    __asm volatile("mrc p15, 0, %0, c0, c0, 0" : "=r"(r));
    return r;
}

static inline uint32_t arm_a_mpidr(void)
{
    uint32_t r;
    __asm volatile("mrc p15, 0, %0, c0, c0, 5" : "=r"(r));
    return r;
}

static inline uint32_t arm_a_cpsr(void)
{
    uint32_t r;
    __asm volatile("mrs %0, cpsr" : "=r"(r));
    return r;
}

static inline void arm_a_irq_disable(void)
{
    __asm volatile("cpsid i" ::: "memory");
}

static inline void arm_a_irq_enable(void)
{
    __asm volatile("cpsie i" ::: "memory");
}

static inline void arm_a_dsb(void)
{
    __asm volatile("dsb" ::: "memory");
}

static inline void arm_a_isb(void)
{
    __asm volatile("isb" ::: "memory");
}

static inline void arm_a_wfi(void)
{
    __asm volatile("wfi" ::: "memory");
}

/* Reads the system control register (SCTLR). */
static inline uint32_t arm_a_sctlr(void)
{
    uint32_t r;
    __asm volatile("mrc p15, 0, %0, c1, c0, 0" : "=r"(r));
    return r;
}

static inline void arm_a_sctlr_set(uint32_t v)
{
    __asm volatile("mcr p15, 0, %0, c1, c0, 0" ::"r"(v) : "memory");
    arm_a_isb();
}
