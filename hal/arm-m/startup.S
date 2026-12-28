/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * ARMv7-M startup: vector table, .data copy, .bss clear, FPU enable.
 * Then hands over to kmain, which never returns.
 */

    .syntax unified
    .cpu cortex-m4
    .thumb

    .section .isr_vector, "a", %progbits
    .global g_vectors
g_vectors:
    .word _estack
    .word Reset_Handler
    .word Default_Handler          /* NMI */
    .word Default_Handler          /* HardFault */
    .word Default_Handler          /* MemManage */
    .word Default_Handler          /* BusFault */
    .word Default_Handler          /* UsageFault */
    .word 0, 0, 0, 0
    .word Default_Handler          /* SVCall */
    .word Default_Handler          /* DebugMon */
    .word 0
    .word hal_pendsv_isr           /* PendSV: context switch, kernel port */
    .word hal_systick_isr           /* SysTick: hal time base + kernel tick */
    /* External interrupts: one shared C entry dispatches to the handler
     * registered with hal_irq_attach(); a line without one spins there. */
    .rept 82
    .word hal_irq_isr
    .endr

    .section .text
    .global Reset_Handler
    .thumb_func
Reset_Handler:
    /* Vector table location */
    ldr r0, =g_vectors
    ldr r1, =0xE000ED08
    str r0, [r1]
    /* FPU: full access to CP10/CP11 */
    ldr r0, =0xE000ED88
    ldr r1, [r0]
    orr r1, r1, #(0xF << 20)
    str r1, [r0]
    dsb
    isb
    /* Copy .data from flash */
    ldr r0, =_sdata
    ldr r1, =_edata
    ldr r2, =_sidata
1:
    cmp r0, r1
    bcs 2f
    ldr r3, [r2], #4
    str r3, [r0], #4
    b 1b
2:
    /* Zero .bss */
    ldr r0, =_sbss
    ldr r1, =_ebss
    movs r2, #0
3:
    cmp r0, r1
    bcs 4f
    str r2, [r0], #4
    b 3b
4:
    bl kmain
    /* Not reached */
5:
    b 5b

    .thumb_func
Default_Handler:
    b Default_Handler
