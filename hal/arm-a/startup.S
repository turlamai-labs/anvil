/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * ARMv7-A startup for the Cortex-A7 port (QEMU virt, i.MX6ULL later).
 *
 * Boots core 0, parks the other cores, sets per-mode stacks, zeroes .bss,
 * installs the vector table, leaves MMU and caches off (the board turns
 * them on once the page table exists), then calls kmain.
 */

    .syntax unified
    .arch armv7-a
    .arm

    .section .text.boot, "ax"
    .global _start
_start:
    /* Park every core except core 0. */
    mrc p15, 0, r0, c0, c0, 5       @ MPIDR
    and r0, r0, #0xFF
    cmp r0, #0
    beq 1f
0:
    wfe
    b 0b
1:
    /* Per-mode stacks (grow down; *_top labels mark the high end). */
    cps #0x12                      @ IRQ
    ldr sp, =irq_stack_top
    cps #0x11                      @ FIQ
    ldr sp, =fiq_stack_top
    cps #0x17                      @ ABT
    ldr sp, =abt_stack_top
    cps #0x1b                      @ UND
    ldr sp, =und_stack_top
    cps #0x1f                      @ SYS
    ldr sp, =sys_stack_top
    cps #0x13                      @ SVC
    ldr sp, =svc_stack_top

    /* Zero .bss: no C runtime does it here, and RAM is not zero on a real
     * board (a bootloader leaves its own data behind). The page table in
     * particular must start as all faults. */
    ldr r0, =_sbss
    ldr r1, =_ebss
    mov r2, #0
2:
    cmp r0, r1
    bhs 3f
    str r2, [r0], #4
    b 2b
3:

    /* Vector table. */
    ldr r0, =g_vectors
    mcr p15, 0, r0, c12, c0, 0     @ VBAR
    dsb
    isb

    /* Interrupts masked; MMU, caches and alignment checking off for now. */
    cpsid if
    mrc p15, 0, r0, c1, c0, 0      @ SCTLR
    bic r0, r0, #0x1               @ M  MMU off
    bic r0, r0, #0x4               @ C  D-cache off
    bic r0, r0, #0x1000            @ I  I-cache off
    mcr p15, 0, r0, c1, c0, 0
    isb

    /* Cortex-A7: SMP bit in ACTLR, required for LDREX/STREX across cores. */
    mrc p15, 0, r0, c1, c0, 1      @ ACTLR
    orr r0, r0, #(1 << 6)
    mcr p15, 0, r0, c1, c0, 1
    isb

    bl kmain
    b .

    /* Exception vectors, 4 bytes apart. VBAR keeps only bits [31:5], so the
     * table must be 32-byte aligned or every exception lands in the wrong
     * entry; the linker places .text.boot first, which is no guarantee. */
    .section .text.boot
    .balign 32
    .global g_vectors
g_vectors:
    b .                            @ reset: not reached through VBAR
    b vector_undef
    b vector_svc
    b vector_pabt
    b vector_dabt
    b .                            @ reserved
    b vector_irq
    b vector_fiq

    /* Shared entry. Each exception mode has its own stack and its own
     * SPSR, so the whole entry stays in the mode it was taken in: save
     * the caller-saved registers and the return address on the mode's
     * stack, call C with (pc, spsr) in r0/r1, restore, and return with
     * `movs pc, lr`: the address in lr is already the exact return
     * address (adjusted above), and the S bit reloads CPSR from the
     * SPSR of the mode. This is why the per-mode stacks below exist. */
    .macro vec_entry, link_adjust, c_handler
    sub lr, lr, #\link_adjust
    push {r0-r3, r12, lr}
    mrs r1, spsr
    mov r0, lr
    bl \c_handler
    pop {r0-r3, r12, lr}
    movs pc, lr
    .endm

vector_undef:
    vec_entry 4, hal_exc_undef
vector_pabt:
    vec_entry 4, hal_exc_pabt
vector_dabt:
    vec_entry 8, hal_exc_dabt
vector_irq:
    vec_entry 4, hal_irq_isr
vector_svc:
    vec_entry 0, hal_svc_isr
vector_fiq:
    vec_entry 4, hal_fiq_isr

    /* Stacks. ------------------------------------------------------------ */
    .section .bss
    .align 3
    .space 0x2000
sys_stack_top:
    .space 0x2000
fiq_stack_top:
    .space 0x2000
abt_stack_top:
    .space 0x2000
und_stack_top:
    .space 0x4000
irq_stack_top:
    .space 0x8000
svc_stack_top:
