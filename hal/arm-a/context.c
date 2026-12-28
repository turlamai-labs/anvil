/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * Kernel thread context for the Cortex-A port: the two halves of a stack
 * swap. hal_ctx_make (below) writes the frame a never-run thread needs;
 * hal_ctx_switch and hal_ctx_start (context.S) swap stacks in assembly,
 * because after the stack pointer changes nothing the compiler assumed
 * about the stack holds, and a C function would restore its own saved
 * registers from the other thread's stack.
 *
 * The frame is what hal_ctx_switch pushes and pops: r4-r11 and lr, nine
 * words. A thread's entry point and argument ride in r4 and r5, which
 * the pop hands to hal_ctx_start, the address in lr.
 */

#include <hal/hal.h>

/* Called when a thread function returns. */
void hal_ctx_returned(void);

/* context.S: the trampoline a made frame "returns" into. */
void hal_ctx_start(void);

uintptr_t hal_ctx_make(uintptr_t stack_top, void (*entry)(void *), void *arg)
{
    /* AAPCS: the stack is kept 8-byte aligned at a public interface. */
    uint32_t *sp = (uint32_t *)(stack_top & ~(uintptr_t)7u);
    sp -= 9;
    sp[0] = (uint32_t)(uintptr_t)entry; /* r4 */
    sp[1] = (uint32_t)(uintptr_t)arg;   /* r5 */
    for (unsigned i = 2; i < 8; i++) {
        sp[i] = 0;                      /* r6-r11 */
    }
    sp[8] = (uint32_t)(uintptr_t)hal_ctx_start; /* lr */
    return (uintptr_t)sp;
}

void hal_ctx_returned(void)
{
    hal_panic("thread function returned: a thread ends with k_thread_exit()");
}
