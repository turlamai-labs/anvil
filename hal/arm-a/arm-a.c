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

/* Generic timer line: keeps the period, then hands the tick to the kernel.
 * The interrupt of a one-shot that ended a tickless sleep was already
 * counted by hal_tick_wake; the line is edge-triggered, so it is still
 * latched here and is acknowledged without a tick. */
static void timer_isr(void)
{
    if (arm_a_timer_take_oneshot()) {
        return;
    }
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
    hal_gic_set_edge(ARM_A_TIMER_IRQ);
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

/* The full frame, as vector_svc and vector_irq push it: r0-r3, r4-r11,
 * r12, lr. */
typedef struct {
    uint32_t r0, r1, r2, r3;
    uint32_t r4, r5, r6, r7, r8, r9, r10, r11;
    uint32_t r12, lr;
} arm_a_svc_frame_t;

static void hal_user_ctx_save_frame(const arm_a_svc_frame_t *f, uint32_t spsr, hal_user_ctx *c);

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
        hal_user_resume(HAL_USER_FAULTED, 0);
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
        /* The kernel may answer a fault on a program's own memory by
         * changing the table (copy-on-write): the instruction is then
         * retried, nothing else having changed. */
        if (hal_user_fault(far, write)) {
            return;
        }
        k_printf("user fault: %s: pc=%#" PRIx32 " far=%#" PRIx32 " %s%s\n", kind, lr, far,
                 fsr_kind(fsr, write), write ? " on write" : "");
        hal_user_resume(HAL_USER_FAULTED, 0);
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

/* The IRQ vector lands here with the CPU's IRQ line masked, the frame
 * holding every register (vector_irq uses the full entry). The device
 * is dealt with first; then, if the interrupt hit a program, the
 * kernel may take the CPU away from it: it keeps the program's
 * registers from the frame and says so, and the program is suspended
 * exactly where it was, to be run again from the kernel's loop. */
void hal_irq_entry(uint32_t lr, uint32_t spsr, uint32_t *frame)
{
    (void)lr;
    hal_irq_isr();
    if (from_user(spsr)) {
        hal_user_ctx saved;
        hal_user_ctx_save_frame((const arm_a_svc_frame_t *)frame, spsr, &saved);
        if (hal_user_preempt(&saved)) {
            hal_user_resume(HAL_USER_SUSPENDED, 0);
        }
    }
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

/* The trap the kernel is answering: kept so hal_user_ctx_save can copy
 * the user's registers out of it. */
static arm_a_svc_frame_t *s_svc_frame;
static uint32_t s_svc_spsr;
/* The kernel's SVC-mode stack pointer when hal_user_enter was called:
 * hal_user_ctx_load puts it back, so a process switch abandons the
 * handler's frames instead of leaking them. */
static uint32_t s_svc_top;

void hal_svc_entry(uint32_t lr, uint32_t spsr, uint32_t *frame)
{
    (void)lr;
    arm_a_svc_frame_t *f = (arm_a_svc_frame_t *)frame;
    if (!from_user(spsr)) {
        hal_panic("svc from privileged mode: nr=%" PRIu32, f->r0);
    }
    s_svc_frame = f;
    s_svc_spsr = spsr;
    if (f->r0 == HAL_SYS_EXIT) {
        hal_user_resume(HAL_USER_EXITED, f->r1);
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
static int s_outcome;   /* HAL_USER_EXITED, HAL_USER_FAULTED or HAL_USER_SUSPENDED */

/* Both entry points save where the kernel resumes when the program stops
 * (the instruction after the jump, this stack) and come back through the
 * same epilogue: a program's exit lands in the frame of the call that
 * entered it, so a resumed program needs a fresh frame of its own. */
static void user_prologue(void)
{
    s_outcome = HAL_USER_EXITED;
    s_exit_code = 0;
    s_resume_cpsr = arm_a_cpsr();
    arm_a_irq_disable();
    __asm__ volatile("mov %0, sp" : "=r"(s_resume_sp));
    s_svc_top = s_resume_sp;
}

static int user_epilogue(uint32_t *exit_code)
{
    hal_mmu_user_clear();
    *exit_code = s_exit_code;
    return s_outcome;
}

int hal_user_enter(uintptr_t entry, uintptr_t sp, uint32_t arg, uint32_t *exit_code)
{
    /* The kernel's table stays in TTBR1; the low half is the program's
     * (hal_mmu_user_switch), so the kernel keeps running on its own
     * addresses while the program runs on its own. */
    user_prologue();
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
    return user_epilogue(exit_code);
}

int hal_user_enter_ctx(const hal_user_ctx *ctx, uint32_t *exit_code)
{
    /* A program that was saved mid-way (fork) resumes from its saved
     * registers; its table must already be in TTBR0. Interrupts are
     * masked here: hal_user_ctx_load hands the registers over one by
     * one, and an interrupt handler in between would clobber them. The
     * program's own cpsr re-enables them on the return to user mode. */
    user_prologue();
    s_resume_pc = (uint32_t)&&resumed;
    /* An asm goto with the label as its target, even an empty one: without
     * it the compiler sees no jump to the label and takes its address as
     * the function's, which would re-enter this function on every exit. */
    __asm__ volatile goto("" : : : : resumed);
    hal_user_ctx_load(ctx);
resumed:
    /* The program had every register; what the compiler kept in them
     * across the call must be reloaded from this frame. */
    __asm__ volatile("" : : : "r0", "r1", "r2", "r3", "r4", "r5", "r6", "r7", "r8", "r9", "r10", "r11",
                     "r12", "cc", "memory");
    return user_epilogue(exit_code);
}

/* Abandons the user program and continues the kernel where
 * hal_user_enter left off: from the SVC handler (exit, with the code) or
 * from an abort handler (fault). In both cases the exception is not
 * returned from, so the mode stays what the handler runs in (SVC or ABT)
 * and is set back to SVC here. Never returns. */
void hal_user_resume(int outcome, uint32_t code)
{
    hal_mmu_user_clear();
    s_outcome = outcome;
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

/* User contexts ------------------------------------------------------------
 *
 * A process is its registers and its table. The SVC frame holds the
 * user's registers (vector_svc saves all of them); the user's banked sp
 * and lr are read in SYS mode, which shares them. Saved into a
 * hal_user_ctx, that is a complete point to resume from.
 */

static void user_sp_lr(uint32_t *sp, uint32_t *lr)
{
    /* Fixed registers: in SYS mode sp and lr are the user's, so neither
     * may hold one of ours; the compiler must not pick them. */
    register uint32_t p_sp __asm__("r0") = (uint32_t)sp;
    register uint32_t p_lr __asm__("r1") = (uint32_t)lr;
    __asm__ volatile(
        "mrs r3, cpsr\n\t"
        "bic r2, r3, #0x1f\n\t"
        "orr r2, r2, #0x1f\n\t"
        "msr cpsr_c, r2\n\t" /* SYS mode: privileged, with the user's sp and lr */
        "mov r2, sp\n\t"
        "str r2, [r0]\n\t"
        "mov r2, lr\n\t"
        "str r2, [r1]\n\t"
        "msr cpsr_c, r3\n\t"
        :
        : "r"(p_sp), "r"(p_lr)
        : "r2", "r3", "memory");
}

static void hal_user_ctx_save_frame(const arm_a_svc_frame_t *f, uint32_t spsr, hal_user_ctx *c)
{
    c->r0 = f->r0;
    c->r1 = f->r1;
    c->r2 = f->r2;
    c->r3 = f->r3;
    c->r4 = f->r4;
    c->r5 = f->r5;
    c->r6 = f->r6;
    c->r7 = f->r7;
    c->r8 = f->r8;
    c->r9 = f->r9;
    c->r10 = f->r10;
    c->r11 = f->r11;
    c->r12 = f->r12;
    user_sp_lr(&c->sp_usr, &c->lr_usr);
    c->pc = f->lr;
    c->cpsr = spsr;
}

void hal_user_ctx_save(hal_user_ctx *c)
{
    if (!s_svc_frame) {
        hal_panic("hal_user_ctx_save outside a system call");
    }
    hal_user_ctx_save_frame(s_svc_frame, s_svc_spsr, c);
}

void hal_user_ctx_restart(hal_user_ctx *c)
{
    /* The T bit of the saved cpsr says which instruction set the program
     * ran in: a Thumb SVC is 2 bytes, an ARM one 4. */
    c->pc -= (c->cpsr & 0x20u) != 0u ? 2u : 4u;
}

void hal_user_ctx_load(const hal_user_ctx *to)
{
    register uint32_t base __asm__("r0") = (uint32_t)to;
    register uint32_t ksp __asm__("r1") = s_svc_top;
    /* Everything is read from the context before the stack pointer and
     * the registers are given away; r0 goes last because it is the base. */
    __asm__ volatile(
        "ldr r2, [r0, #52]\n\t"    /* sp_usr */
        "ldr r3, [r0, #56]\n\t"    /* lr_usr */
        "ldr r12, [r0, #60]\n\t"   /* pc */
        "msr cpsr_c, #0x1f\n\t"    /* SYS mode */
        "mov sp, r2\n\t"
        "mov lr, r3\n\t"
        "msr cpsr_c, #0x13\n\t"    /* SVC mode */
        "ldr r2, [r0, #64]\n\t"    /* cpsr */
        "msr spsr_fsxc, r2\n\t"
        "mov lr, r12\n\t"
        "mov sp, r1\n\t"           /* the kernel's stack, back at its top */
        "ldm r0, {r4-r11}\n\t"
        "ldr r12, [r0, #32]\n\t"
        "ldr r3, [r0, #48]\n\t"
        "ldr r2, [r0, #44]\n\t"
        "ldr r1, [r0, #40]\n\t"
        "ldr r0, [r0, #36]\n\t"
        "movs pc, lr\n\t"
        :
        : "r"(base), "r"(ksp)
        : "r2", "r3", "r12", "lr", "memory");
    __builtin_unreachable();
}
