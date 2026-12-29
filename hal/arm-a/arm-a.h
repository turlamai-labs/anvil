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

/* SCTLR bits this port sets or clears. */
#define SCTLR_MMU (1u << 0)
#define SCTLR_DCACHE (1u << 2)
#define SCTLR_ICACHE (1u << 12)

/* MMU registers -------------------------------------------------------------
 *
 * Translation, fault reporting and cache maintenance. The ARMv7-A encodings:
 * TTBR0 c2, c0, 0; TTBCR c2, c0, 2; DACR c3, c0, 0; DFSR c5, c0, 0; IFSR
 * c5, c0, 1; DFAR c6, c0, 0; IFAR c6, c0, 2; ICIALLU c7, c5, 0; BPIALL
 * c7, c5, 6; TLBIALL c8, c7, 0. */

static inline void arm_a_ttbr0_set(uint32_t v)
{
    __asm volatile("mcr p15, 0, %0, c2, c0, 0" ::"r"(v) : "memory");
}

static inline uint32_t arm_a_ttbr0(void)
{
    uint32_t r;
    __asm volatile("mrc p15, 0, %0, c2, c0, 0" : "=r"(r));
    return r & ~0x3FFFu;
}

static inline void arm_a_ttbcr_set(uint32_t v)
{
    __asm volatile("mcr p15, 0, %0, c2, c0, 2" ::"r"(v) : "memory");
}

static inline void arm_a_dacr_set(uint32_t v)
{
    __asm volatile("mcr p15, 0, %0, c3, c0, 0" ::"r"(v) : "memory");
}

static inline void arm_a_icache_invalidate(void)
{
    __asm volatile("mcr p15, 0, %0, c7, c5, 0" ::"r"(0u) : "memory");
}

static inline void arm_a_branch_flush(void)
{
    __asm volatile("mcr p15, 0, %0, c7, c5, 6" ::"r"(0u) : "memory");
}

static inline void arm_a_tlb_flush(void)
{
    __asm volatile("mcr p15, 0, %0, c8, c7, 0" ::"r"(0u) : "memory");
    arm_a_dsb();
}

/* Fault status and address, for the abort handlers. */
static inline uint32_t arm_a_dfsr(void)
{
    uint32_t r;
    __asm volatile("mrc p15, 0, %0, c5, c0, 0" : "=r"(r));
    return r;
}

static inline uint32_t arm_a_ifsr(void)
{
    uint32_t r;
    __asm volatile("mrc p15, 0, %0, c5, c0, 1" : "=r"(r));
    return r;
}

static inline uint32_t arm_a_dfar(void)
{
    uint32_t r;
    __asm volatile("mrc p15, 0, %0, c6, c0, 0" : "=r"(r));
    return r;
}

static inline uint32_t arm_a_ifar(void)
{
    uint32_t r;
    __asm volatile("mrc p15, 0, %0, c6, c0, 2" : "=r"(r));
    return r;
}

/* Generic timer -------------------------------------------------------------
 *
 * Every ARMv7-A core has a free-running 64-bit counter driven by a fixed
 * frequency (CNTFRQ) and a comparator: the timer interrupt fires when
 * the counter minus the comparator reaches the value last written to
 * TVAL. The virtual timer is used here, the one a hypervisor would also
 * expose, because it is the one Linux uses on these boards. */

/* PPI number of the virtual timer in the GIC. */
#define ARM_A_TIMER_IRQ 27u

/* Counter frequency in Hz, fixed by the board. */
static inline uint32_t arm_a_cntfrq(void)
{
    uint32_t r;
    __asm volatile("mrc p15, 0, %0, c14, c0, 0" : "=r"(r));
    return r;
}

/* The 64-bit counter, as a 64-bit value. */
static inline uint64_t arm_a_cntvct(void)
{
    uint32_t lo, hi;
    __asm volatile("mrrc p15, 1, %0, %1, c14" : "=r"(lo), "=r"(hi));
    return ((uint64_t)hi << 32) | lo;
}

/* Arms the virtual timer to fire `ticks` counter increments from now.
 * The timer is periodic only because the handler calls this again.
 * Register encodings (ARMv7-A, B4.1): CNTV_CTL is c14, c3, 1 and
 * CNTV_TVAL is c14, c3, 0; the opc2 bit is the other way round from
 * what one would guess. */
static inline void arm_a_timer_arm(uint32_t ticks)
{
    __asm volatile("mcr p15, 0, %0, c14, c3, 0" ::"r"(ticks) : "memory");
}

static inline void arm_a_timer_enable(bool on)
{
    __asm volatile("mcr p15, 0, %0, c14, c3, 1" ::"r"(on ? 1u : 0u) : "memory");
    arm_a_isb();
}

/* In hal/arm-a/gtimer.c: starts the periodic tick at `hz` and re-arms it
 * from the handler. */
void arm_a_timer_start(unsigned hz);
void arm_a_timer_rearm(unsigned hz);

/* True once after a one-shot fired while its interrupt was masked: the
 * interrupt is still latched in the controller, and the handler
 * acknowledges it without counting a tick (hal_tick_wake did). */
bool arm_a_timer_take_oneshot(void);

/* CNTV_CTL: bit 0 ENABLE, bit 1 IMASK, bit 2 ISTATUS (the timer condition
 * is met, so the interrupt is pending whatever IMASK says). */
static inline uint32_t arm_a_timer_status(void)
{
    uint32_t r;
    __asm volatile("mrc p15, 0, %0, c14, c3, 1" : "=r"(r));
    return r;
}
