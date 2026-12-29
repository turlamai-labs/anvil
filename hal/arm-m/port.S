/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * Cortex-M context switch (PendSV handler) for the RTOS port.
 *
 * Saves the software frame {r4-r11, LR} and, if the hardware frame is an
 * extended (FP) frame, {s16-s31} onto the outgoing task's PSP. Then asks the
 * scheduler for the next task and restores its frames.
 *
 * Contract with rtos/kernel/k_task.c:
 *   - k_task.sp is the first field of struct k_task (zero offset).
 *   - The initial frame laid out by k_task_create() ends with EXC_RETURN
 *     below r4, so `ldmia {r4-r11, lr}` restores LR = EXC_RETURN.
 */

    .syntax unified
    .cpu cortex-m4
    .fpu fpv4-sp-d16
    .thumb

    .section .text
    .global hal_pendsv_isr
    .thumb_func
hal_pendsv_isr:
    mov r0, lr
    tst lr, #4
    ite eq
    mrseq r0, msp          /* interrupted code used MSP (first switch) */
    mrsne r0, psp         /* interrupted code used PSP (a task) */

    ldr r2, =k_cur
    ldr r2, [r2]
    cbz r2, .Lswitch_in

    /* Save outgoing task. */
    tst lr, #0x10
    it eq
    vstmdbeq r0!, {s16-s31}   /* only when the hardware frame is extended */
    stmdb r0!, {r4-r11, lr}
    str r0, [r2]
    mov r0, r2
    bl k_sched_switch
    b .Lload

.Lswitch_in:
    movs r0, 0
    bl k_sched_switch

.Lload:
    ldr r0, [r0]             /* next->sp */
    ldmia r0!, {r4-r11, lr}  /* LR = next task's EXC_RETURN */
    tst lr, #0x10
    it eq
    vldmiaeq r0!, {s16-s31}
    msr psp, r0
    bx lr                    /* exception return into the next task */
