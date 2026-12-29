/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * Hardware abstraction layer.
 *
 * This is the only interface the kernels use to talk to a CPU or a board.
 * Nothing in kernel/ may include a CPU header or contain inline assembly;
 * every architecture or board difference lives in hal/ or boards/.
 */

#pragma once

#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Console ------------------------------------------------------------------ */

void hal_console_putc(char c);

/* Console output with a small printf subset (%c %s %d %u %x %p %%, width,
 * zero padding). '\n' is translated to '\r\n'. Returns the number of
 * characters written. */
int k_printf(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

/* va_list variant, used by hal_panic. */
int kv_printf(const char *fmt, va_list ap);

/* Interrupts --------------------------------------------------------------- */

bool hal_irq_enabled(void);
void hal_irq_enable(void);
void hal_irq_disable(void);

/* Nestable critical section. Returns the previous mask state; pass it back to
 * hal_critical_exit(). */
bool hal_critical_enter(void);
void hal_critical_exit(bool prev);

/* Request a context switch from the scheduler (pends the switch exception). */
void hal_context_switch(void);

/* True while executing an interrupt handler. Kernels use it to refuse
 * blocking calls from ISR context. */
bool hal_in_isr(void);

/* External interrupt lines ----------------------------------------------- */

/* Board: brings the interrupt controller up before any line is attached.
 * On Cortex-A the controller is a board device (a GICv2 on the boards this
 * kernel targets) and this tells the HAL where it is; hal_irq_init calls
 * it. On Cortex-M the controller is the CPU's own and the port needs
 * nothing from the board, so no Cortex-M board defines this. */
void hal_board_irq_init(void);

/* Initializes the interrupt controller through the board above. */
void hal_irq_init(void);

/* Routes an interrupt line to a handler and enables the line. The handler
 * runs with interrupts masked to the priority of the line. */
void hal_irq_attach(unsigned irq, void (*handler)(void));

/* Forces an interrupt line pending, exactly as a peripheral assertion
 * would. Used by tests and by software-triggered interrupts. */
void hal_irq_pend(unsigned irq);

/* Wait until the next interrupt. Safe to call from the idle task. */
void hal_wait_for_interrupt(void);

/* Time --------------------------------------------------------------------- */

/* Kernel tick frequency in Hz. Fixed per board. */
uint32_t hal_tick_hz(void);

/* Milliseconds since boot (free running, wraps after ~49 days). */
uint32_t hal_millis(void);

/* Tickless idle --------------------------------------------------------------
 * The kernel's idle task stops the periodic tick while nothing is ready,
 * so that the CPU sleeps through its own tick interrupt. Both calls run
 * with interrupts masked, around hal_wait_for_interrupt(). */

/* Stops the tick. `ticks` is how many ticks the kernel may sleep before it
 * needs the tick again (0: no deadline known). The HAL never sleeps longer
 * than it can measure in one go and may be woken earlier by any interrupt;
 * it calls the board's hal_board_sleep(). A tick that fired just before
 * this call is left pending and nothing is stopped: returns false, and
 * hal_tick_wake() then reports nothing. */
bool hal_tick_sleep(uint32_t ticks);

/* Calls the board's hal_board_wake(), counts the ticks that passed while
 * the tick was stopped, advances hal_millis() by them and restarts the
 * periodic tick. Returns the counted ticks; a fraction of a tick is kept,
 * not lost, so hal_millis() does not drift. */
uint32_t hal_tick_wake(void);

/* Board hooks around the sleep instruction. A board that can go deeper
 * than the sleep the instruction enters (a lower clock, a regulator, a
 * stop mode with a wake-up timer) does it in hal_board_sleep and puts
 * everything back in hal_board_wake. Weak empty defaults live in hal/. */
void hal_board_sleep(void);
void hal_board_wake(void);

/* Boot --------------------------------------------------------------------- */

/* Configures clocks, console and the kernel tick. Called once from kmain. */
void hal_board_init(void);

/* Prints CPU and board identification to the console. */
void hal_boot_info(void);

/* Board: the kernel's address of the index-th virtio-mmio device on the
 * board (0 when the board has none or index is past the last one). A
 * board with virtio maps the region and returns the device's registers;
 * the unix profile asks and binds a driver to each device it knows
 * (unix/kernel/k_virtio_blk.c). The weak default answers 0: no device. */
uintptr_t hal_board_virtio_mmio(unsigned index);

/* User mode (unix profile) -------------------------------------------------- */

/* How a program stopped when hal_user_enter or hal_user_enter_ctx
 * returns. EXITED: the exit system call, with its code in *exit_code.
 * FAULTED: the program faulted; the HAL printed the fault and the code
 * is 0. SUSPENDED: the kernel took the CPU away (a switch inside a
 * system call, or an interrupt the kernel turned into a preemption);
 * the program's registers were handed to the kernel and it is to be
 * resumed with hal_user_ctx_load or hal_user_enter_ctx. */
#define HAL_USER_EXITED 0
#define HAL_USER_FAULTED (-1)
#define HAL_USER_SUSPENDED 1

/* Runs the user program at `entry` (a user address) on the user stack
 * ending at `sp`, with `arg` in r0, and returns when the program stops:
 * HAL_USER_EXITED, HAL_USER_FAULTED or HAL_USER_SUSPENDED (see above).
 * On Cortex-M this does not exist. The page table for the low half must already be the program's
 * (hal/mmu.h). Interrupts stay enabled in user mode.
 *
 * The program may clobber every register: the callee-saved ones are
 * saved here and restored before the return, so the kernel's own state
 * survives a program that does not know about it. */
int hal_user_enter(uintptr_t entry, uintptr_t sp, uint32_t arg, uint32_t *exit_code);

/* A user context: every register the program owns at a system call, and
 * the point to resume from. The layout is what hal_user_ctx_load reads
 * in one pass (r4-r12, r0-r3, the user's banked sp and lr, pc, cpsr). */
typedef struct hal_user_ctx {
    uint32_t r4, r5, r6, r7, r8, r9, r10, r11, r12;
    uint32_t r0, r1, r2, r3;
    uint32_t sp_usr, lr_usr;
    uint32_t pc, cpsr;
} hal_user_ctx;

/* Cortex-A: from inside a system call handler, copies the program's
 * registers into *ctx. */
void hal_user_ctx_save(hal_user_ctx *ctx);

/* Cortex-A: backs the saved pc up to the trap instruction the saved
 * program called with (SVC: 2 bytes in Thumb, 4 in ARM), so that the
 * program makes the same call again when it is resumed, with the same
 * r0-r3: a system call that blocked is restarted, not resumed. */
void hal_user_ctx_restart(hal_user_ctx *ctx);

/* Cortex-A: resumes the program from *ctx (after the kernel has put the
 * program's table in TTBR0 with hal_mmu_user_switch): the registers, the
 * user stack and the return address are the context's. This is how a
 * kernel switches processes inside a system call: a forked child from a
 * copy of its parent's context (r0 = 0). Never returns: the next
 * hal_user_enter or hal_user_enter_ctx returns to its caller instead. */
void hal_user_ctx_load(const hal_user_ctx *ctx) __attribute__((noreturn));

/* Cortex-A: like hal_user_enter, for a program that resumes from a saved
 * context instead of starting at its entry (a parent after its child
 * exited). Returns the same way as hal_user_enter. Call this rather than
 * hal_user_ctx_load when the kernel is not inside a system call: the
 * program's next stop lands in this call's frame. */
int hal_user_enter_ctx(const hal_user_ctx *ctx, uint32_t *exit_code);

/* Kernel: an interrupt hit a program, and `saved` holds the registers
 * it had. Returns true to take the CPU away from it: the kernel keeps
 * the context (copies it where it resumes the program from) and the
 * HAL then suspends the program, so the kernel's loop can run another
 * one; false to let the program continue from where the interrupt hit
 * it. Called from the interrupt handler, interrupts masked. */
bool hal_user_preempt(const hal_user_ctx *saved);

/* The kernel's answer to a data abort in user mode at address `far`
 * (Cortex-A; called from the abort handler). The kernel returns true
 * when it has changed the process's table so that the instruction can
 * be retried (copy-on-write: the section was shared and read-only, and
 * is now the process's own), and the faulting instruction is retried.
 * False: the program is at fault and is stopped. */
bool hal_user_fault(uint32_t far, bool write);

/* Cortex-A: ends the running program's turn from inside a system call
 * handler: the program does not return there. `outcome` is what the
 * hal_user_enter_ctx call that ran it returns (HAL_USER_SUSPENDED to
 * have the kernel's loop run something else, the program's registers
 * having been saved by the kernel first). Never returns. Interrupts
 * must be masked before the call when the handler did not mask them. */
void hal_user_resume(int outcome, uint32_t code) __attribute__((noreturn));

/* Kernel: handles the system call `nr` made from user mode with arguments
   a0 to a2 (in r0 to r3 of the trap); the return value is the user's r0
   after the trap. Number 0 is exit and is handled by the HAL. Addresses
   passed in are user addresses, valid only while the program runs. */
uint32_t hal_user_syscall_handler(uint32_t nr, uint32_t a0, uint32_t a1, uint32_t a2);

/* Kernel threads (unix profile) --------------------------------------------- */

/* Makes the stack frame a never-run thread starts from: nine words below
 * `stack_top` (8-byte aligned), such that the first hal_ctx_switch to the
 * returned stack pointer enters `entry(arg)`. A thread function that
 * returns ends in a panic; the kernel ends threads itself. */
uintptr_t hal_ctx_make(uintptr_t stack_top, void (*entry)(void *), void *arg);

/* Swaps stacks: pushes the callee-saved registers and the return address
 * on the running thread's stack, stores the resulting stack pointer in
 * *save, loads `load` into the stack pointer and pops the same frame.
 * Returns when another thread switches back. The caller masks interrupts
 * across the call. On Cortex-M this does not exist (the port switches
 * through PendSV instead). */
void hal_ctx_switch(uintptr_t *save, uintptr_t load);

/* Fatal -------------------------------------------------------------------- */

/* Prints the message and spins forever with interrupts disabled. */
void hal_panic(const char *fmt, ...) __attribute__((noreturn, format(printf, 1, 2)));

/* Freestanding libc subset ------------------------------------------------- */

void *memcpy(void *dst, const void *src, size_t n);
void *memset(void *dst, int c, size_t n);
size_t strlen(const char *s);

/* Kernel entry implemented by each profile. Called by the startup code once
 * .data is copied and .bss is zeroed. Never returns. */
void kmain(void) __attribute__((noreturn));

/* Interrupt handlers implemented by the kernel port. Weak defaults live in
 * hal/ so that a profile without a tick source still links. */
void hal_tick_isr(void);
/* Shared entry for every external interrupt line (vector table entry on
 * Cortex-M); dispatches to the handler registered with hal_irq_attach(). */
void hal_irq_isr(void);
/* Context switch handler (vector table entry). Implemented by the hal port
 * (hal/arm-m/port.S on Cortex-M). */
void hal_pendsv_isr(void);
