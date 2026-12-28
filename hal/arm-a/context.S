/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * Stack swap for kernel threads (see hal/arm-a/context.c).
 *
 *   void hal_ctx_switch(uintptr_t *save, uintptr_t load)
 *
 * r0 = save, r1 = load. The frame is nine words: r4-r11 and lr, lowest
 * address first, which is also what hal_ctx_make writes for a thread
 * that has never run.
 *
 * A thread that has never run gets lr = hal_ctx_start from its made frame,
 * so the pop below "returns" into it: it moves the argument (r5, made) to
 * r0 and jumps to the entry point (r4, made). lr points at the panic for a
 * thread function that returns.
 */

    .syntax unified
    .arch armv7-a
    .arm

    .section .text
    .global hal_ctx_switch
    .type hal_ctx_switch, %function
hal_ctx_switch:
    push {r4-r11, lr}
    str sp, [r0]
    mov sp, r1
    pop {r4-r11, lr}
    bx lr
    .size hal_ctx_switch, . - hal_ctx_switch

    .global hal_ctx_start
    .type hal_ctx_start, %function
hal_ctx_start:
    ldr lr, =hal_ctx_returned
    mov r0, r5
    bx r4
    .size hal_ctx_start, . - hal_ctx_start
