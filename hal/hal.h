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

/* Boot --------------------------------------------------------------------- */

/* Configures clocks, console and the kernel tick. Called once from kmain. */
void hal_board_init(void);

/* Prints CPU and board identification to the console. */
void hal_boot_info(void);

/* User mode (unix profile) -------------------------------------------------- */

/* Runs the user program at `entry` (a user address) on the user stack
 * ending at `sp`, with `arg` in r0, and returns when the program stops:
 * 0 when it called the exit system call (the code is in *exit_code), -1
 * when it faulted (the fault was printed). On Cortex-M this does not
 * exist. The page table for the low half must already be the program's
 * (hal/mmu.h). Interrupts stay enabled in user mode. */
int hal_user_enter(uintptr_t entry, uintptr_t sp, uint32_t arg, uint32_t *exit_code);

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
