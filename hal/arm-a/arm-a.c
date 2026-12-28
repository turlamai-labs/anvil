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
#include <hal/mmu.h>
#include <hal/user.h>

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

/* The IRQ vector lands here (hal_irq_entry, below) with the CPU's IRQ line
 * masked; this is the HAL contract the RTOS profile keeps as well. */
void hal_irq_isr(void)
{
    s_in_isr = true;
    hal_gic_dispatch();
    s_in_isr = false;
}

/* Exception frame as the vector entry saves it (startup.S): r0, r1, r2,
 * r3, r12, lr, in that order, lowest address first. */
typedef struct {
    uint32_t r0, r1, r2, r3, r12, lr;
} arm_a_frame_t;

/* The vector table calls these with (pc, spsr, frame); see startup.S. */
void hal_exc_undef(uint32_t lr, uint32_t spsr, uint32_t *frame);
void hal_exc_pabt(uint32_t lr, uint32_t spsr, uint32_t *frame);
void hal_exc_dabt(uint32_t lr, uint32_t spsr, uint32_t *frame);
void hal_irq_entry(uint32_t lr, uint32_t spsr, uint32_t *frame);
void hal_svc_entry(uint32_t lr, uint32_t spsr, uint32_t *frame);
void hal_fiq_entry(uint32_t lr, uint32_t spsr, uint32_t *frame);
void hal_user_resume(int faulted, uint32_t code);

static bool from_user(uint32_t spsr)
{
    return (spsr & 0x1Fu) == 0x10u;
}

static void fault(const char *kind, uint32_t lr, uint32_t spsr)
{
    if (from_user(spsr)) {
        k_printf("user fault: %s at pc=%#" PRIx32 "\n", kind, lr);
        hal_user_resume(1, 0);
    }
    hal_panic("%s: lr=%#" PRIx32 " spsr=%#" PRIx32, kind, lr, spsr);
}

/* Short-descriptor fault status, the four kinds this port's tables can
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

static void abort_fault(const char *kind, uint32_t lr, uint32_t spsr, uint32_t far,
                       uint32_t fsr, bool write)
{
    if (from_user(spsr)) {
        k_printf("user fault: %s: pc=%#" PRIx32 " far=%#" PRIx32 " %s%s\n", kind, lr, far,
                 fsr_kind(fsr, write), write ? " on write" : "");
        hal_user_resume(1, 0);
    }
    hal_panic("%s: pc=%#" PRIx32 " far=%#" PRIx32 " %s%s", kind, lr, far,
              fsr_kind(fsr, write), write ? " on write" : "");
}

void hal_exc_undef(uint32_t lr, uint32_t spsr, uint32_t *frame)
{
    (void)frame;
    fault("undefined instruction", lr, spsr);
}

void hal_exc_pabt(uint32_t lr, uint32_t spsr, uint32_t *frame)
{
    (void)frame;
    abort_fault("prefetch abort", lr, spsr, arm_a_ifar(), arm_a_ifsr(), false);
}

void hal_exc_dabt(uint32_t lr, uint32_t spsr, uint32_t *frame)
{
    (void)frame;
    uint32_t fsr = arm_a_dfsr();
    abort_fault("data abort", lr, spsr, arm_a_dfar(), fsr, (fsr & (1u << 11)) != 0u);
}

/* The IRQ vector lands here with the CPU's IRQ line masked. */
void hal_irq_entry(uint32_t lr, uint32_t spsr, uint32_t *frame)
{
    (void)lr;
    (void)spsr;
    (void)frame;
    hal_irq_isr();
}

/* The FIQ vector: the kernel uses none, so a FIQ is a configuration error. */
void hal_fiq_entry(uint32_t lr, uint32_t spsr, uint32_t *frame)
{
    (void)frame;
    fault("fiq", lr, spsr);
}

/* System calls ------------------------------------------------------------ */

/* The SVC vector lands here with the user's registers saved in the frame
 * and the kernel running on its own stack and its own table. Number 0
 * ends the program; anything else belongs to the kernel, and whatever
 * the kernel returns is the user's r0 after the trap. */
void hal_svc_entry(uint32_t lr, uint32_t spsr, uint32_t *frame)
{
    (void)lr;
    arm_a_frame_t *f = (arm_a_frame_t *)frame;
    if (!from_user(spsr)) {
        hal_panic("svc from privileged mode: nr=%" PRIu32, f->r0);
    }
    if (f->r0 == HAL_SYS_EXIT) {
        hal_user_resume(0, f->r1);
    }
    f->r0 = hal_user_syscall_handler(f->r0, f->r1, f->r2, f->r3);
}

/* User mode --------------------------------------------------------------- */

/* Where the kernel resumes when the program stops, saved by
 * hal_user_enter: its stack pointer, its program counter and its flags. */
static uint32_t s_resume_sp;
static uint32_t s_resume_pc;
static uint32_t s_resume_cpsr;
static uint32_t s_exit_code;
static int s_faulted;

int hal_user_enter(uintptr_t entry, uintptr_t sp, uint32_t arg, uint32_t *exit_code)
{
    /* The kernel's table stays in TTBR1; the low half is the program's
     * (hal_mmu_user_switch), so the kernel keeps running on its own
     * addresses while the program runs on its own. */
    s_faulted = 0;
    s_exit_code = 0;
    s_resume_cpsr = arm_a_cpsr();
    arm_a_irq_disable();
    __asm__ volatile("mov %0, sp" : "=r"(s_resume_sp));
    s_resume_pc = (uint32_t)&&resumed;
    /* The three values ride in fixed registers, named to the compiler as
     * the asm's inputs; it must not keep anything of its own in them. */
    register uint32_t in_entry __asm__("r4") = (uint32_t)entry;
    register uint32_t in_sp __asm__("r5") = (uint32_t)sp;
    register uint32_t in_arg __asm__("r6") = arg;
    /* `goto` so that the label below is a jump target of this asm: then
     * its address, taken above, is where the kernel really resumes. */
    __asm__ volatile goto(
        /* SYS mode uses the user's registers while staying privileged:
         * that is where the user's stack pointer is set. */
        "msr cpsr_c, #0x1f\n\t"
        "mov sp, %[sp]\n\t"
        /* SVC mode has an SPSR: load it with the CPSR the program is to
         * run with (user mode, interrupts enabled), then return to it. */
        "msr cpsr_c, #0x13\n\t"
        "msr spsr_fsxc, #0x10\n\t"
        "mov r0, %[arg]\n\t"
        "mov lr, %[entry]\n\t"
        "movs pc, lr\n\t"
        :
        : [entry]"r"(in_entry), [sp]"r"(in_sp), [arg]"r"(in_arg)
        : "r0", "r1", "r2", "r3", "r7", "r8", "r9", "r10", "r11", "r12", "lr", "cc", "memory"
        : resumed);
resumed:
    /* Nothing the program touched is trusted here, r4-r6 included. */
    __asm__ volatile("" : : : "r4", "r5", "r6", "memory");
    hal_mmu_user_clear();
    *exit_code = s_exit_code;
    return s_faulted ? -1 : 0;
}

/* Abandons the user program and continues the kernel where
 * hal_user_enter left off: from the SVC handler (exit, with the code) or
 * from an abort handler (fault). In both cases the exception is not
 * returned from, so the mode stays what the handler runs in (SVC or ABT)
 * and is set back to SVC here. Never returns. */
void hal_user_resume(int faulted, uint32_t code)
{
    hal_mmu_user_clear();
    s_faulted = faulted;
    s_exit_code = code;
    register uint32_t in_sp __asm__("r4") = s_resume_sp;
    register uint32_t in_cpsr __asm__("r5") = s_resume_cpsr & 0xFFu;
    register uint32_t in_pc __asm__("r6") = s_resume_pc;
    __asm__ volatile(
        "msr cpsr_c, #0xd3\n\t" /* SVC mode, interrupts masked while the stack changes */
        "mov sp, %[sp]\n\t"
        "msr cpsr_c, %[cpsr]\n\t"
        "bx %[pc]\n\t"
        :
        : [sp]"r"(in_sp), [cpsr]"r"(in_cpsr), [pc]"r"(in_pc)
        : "r0", "r1", "r2", "r3", "r7", "r8", "r9", "r10", "r11", "r12", "lr", "cc", "memory");
    __builtin_unreachable();
}
