/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * ARMv7-A startup for the Cortex-A7 port (QEMU virt, i.MX6ULL later).
 *
 * Two pieces in two sections. .text.boot runs at its load address with
 * the MMU off: it parks the other cores, zeroes .bss, builds the smallest
 * page table that maps the image (hal/arm-a/mmu.c owns the table from then
 * on), turns translation on and jumps to the kernel's link address in the
 * high half. Everything after that runs at its virtual address, so the
 * rest of this file is ordinary code: per-mode stacks, the vector table.
 */

    .syntax unified
    .arch armv7-a
    .arm

/* Must match KVA_OFFSET in the linker script and hal/mmu.h. */
    .equ KVA_OFFSET, 0x80000000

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
    /* .bss, at its physical address. RAM is not zero on a real board. */
    ldr r0, =_sbss
    bic r0, r0, #KVA_OFFSET
    ldr r1, =_ebss
    bic r1, r1, #KVA_OFFSET
    mov r2, #0
2:
    cmp r0, r1
    bhs 3f
    str r2, [r0], #4
    b 2b
3:
    /* Bootstrap table: the HAL's own level-1 table (hal/arm-a/mmu.c), at
     * its physical address. .bss was just zeroed, so every entry is a fault
     * until set here. */
    ldr r0, =hal_arm_a_l1_table
    bic r0, r0, #KVA_OFFSET

    /* Map every 1 MB section the image occupies, from the one _start is
     * in to the one .bss ends in: write-back, privileged only. Each
     * section gets two entries in the one table (ADR 0004): at its
     * physical address, where this code is running (TTBR0, which indexes
     * bits [30:20]), and at its address in the kernel's high half, where
     * the rest of the image is linked (TTBR1, which indexes bits [31:20];
     * the two differ by entry 0x800). */
    adr r1, _start
    lsr r1, r1, #20               @ first section
    lsl r1, r1, #20
    ldr r2, =_ebss
    bic r2, r2, #KVA_OFFSET
    add r2, r2, #0x100000
    lsr r2, r2, #20
    lsl r2, r2, #20               @ first section after the image
    mov r3, #0x40E                 @ section, C, B, AP = privileged (01)
4:
    cmp r1, r2
    bhs 5f
    orr r4, r1, r3
    lsr r5, r1, #18                @ (section >> 20) * 4: the entry's offset
    add r5, r0, r5
    str r4, [r5]
    add r5, r5, #0x2000           @ the same section, high half
    str r4, [r5]
    add r1, r1, #0x100000
    b 4b
5:
    /* One table, two windows: TTBR0 for addresses below 0x80000000 and
     * TTBR1 above it, both pointing at this table. Walk attributes are
     * left at zero (non-cacheable, non-shareable), which means the same in
     * both base registers; the low bits differ in meaning between them. */
    mcr p15, 0, r0, c2, c0, 0      @ TTBR0
    mcr p15, 0, r0, c2, c0, 1      @ TTBR1
    mov r0, #1
    mcr p15, 0, r0, c2, c0, 2      @ TTBCR.N = 1: the split is at 0x80000000
    ldr r0, =0x55555555
    mcr p15, 0, r0, c3, c0, 0      @ DACR: client of every domain
    mov r0, #0
    mcr p15, 0, r0, c7, c5, 0      @ ICIALLU
    mcr p15, 0, r0, c7, c5, 6      @ BPIALL
    mcr p15, 0, r0, c8, c7, 0      @ TLBIALL
    dsb
    mrc p15, 0, r0, c1, c0, 0      @ SCTLR
    ldr r1, =0x1005
    orr r0, r0, r1                @ M, C, I
    mcr p15, 0, r0, c1, c0, 0
    isb
    /* Fetches now go through the table. The next instruction is still
     * fetched at its physical address, which is mapped; jump to the high
     * half, where the rest of the image is linked. */
    ldr pc, =hal_arm_a_start

    /* Everything below is linked in the high half. --------------------- */

    .section .text
    .global hal_arm_a_start
hal_arm_a_start:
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

    /* Vector table. */
    ldr r0, =g_vectors
    mcr p15, 0, r0, c12, c0, 0     @ VBAR
    dsb
    isb

    /* Interrupts stay masked until the kernel enables them. */

    /* Cortex-A7: SMP bit in ACTLR, required for LDREX/STREX across cores. */
    mrc p15, 0, r0, c1, c0, 1      @ ACTLR
    orr r0, r0, #(1 << 6)
    mcr p15, 0, r0, c1, c0, 1
    isb

    b kmain

    /* Exception vectors, 4 bytes apart. VBAR keeps only bits [31:5], so the
     * table must be 32-byte aligned or every exception lands in the wrong
     * entry; the linker places .text first, which is no guarantee. */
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
     * SPSR, so the whole entry stays in the mode it was taken in: save the
     * caller-saved registers and the return address on the mode's stack,
     * and call C with (pc, spsr, frame) in r0/r1/r2, where frame points at
     * the saved r0, r1, r2, r3, r12, lr in that order. The handler may
     * rewrite the frame (a system call returns its result in r0). Restore,
     * and return with `movs pc, lr`: the address in lr is already the exact
     * return address (adjusted above), and the S bit reloads CPSR from the
     * SPSR of the mode. This is why the per-mode stacks below exist. */
    .macro vec_entry, link_adjust, c_handler
    sub lr, lr, #\link_adjust
    push {r0-r3, r12, lr}
    mrs r1, spsr
    mov r0, lr
    mov r2, sp
    bl \c_handler
    pop {r0-r3, r12, lr}
    movs pc, lr
    .endm

    /* The SVC and IRQ entries save the callee-saved registers as well, in
     * the frame after r0-r3: the kernel may keep a copy of the whole user
     * context (hal_user_ctx_save) and resume another process from its
     * own copy (hal_user_ctx_load), which needs the user's r4-r11, not
     * the kernel's. The frame is r0-r3, r4-r11, r12, lr in that order.
     * link_adjust is 0 for SVC (lr is the return address already) and 4
     * for IRQ. */
    .macro vec_entry_full, link_adjust, c_handler
    .if \link_adjust != 0
    sub lr, lr, #\link_adjust
    .endif
    push {r0-r3, r4-r11, r12, lr}
    mrs r1, spsr
    mov r0, lr
    mov r2, sp
    bl \c_handler
    pop {r0-r3, r4-r11, r12, lr}
    movs pc, lr
    .endm

vector_undef:
    vec_entry 4, hal_exc_undef
vector_pabt:
    vec_entry 4, hal_exc_pabt
vector_dabt:
    vec_entry 8, hal_exc_dabt
vector_irq:
    /* The full frame: an interrupt that hits a program may switch to
     * another one, which needs every register the program had. */
    vec_entry_full 4, hal_irq_entry
vector_svc:
    vec_entry_full 0, hal_svc_entry
vector_fiq:
    vec_entry 4, hal_fiq_entry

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
