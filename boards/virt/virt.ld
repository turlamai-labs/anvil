/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * Linker script for QEMU's `virt` machine (32-bit). RAM starts at
 * 0x40000000; QEMU loads the ELF at the physical addresses (LMA) and
 * starts core 0 at the entry point, which is in .text.boot.
 *
 * Three address ranges, one rule (hal/mmu.h): the kernel's virtual address
 * of anything in RAM is its physical address with bit 31 set.
 *
 *   0x40080000        .text.boot, linked at its load address: it runs with
 *                     the MMU off, builds the bootstrap table, enables
 *                     translation and jumps into the kernel's high half.
 *   0xc0081000        the kernel (text, rodata, data, bss), linked here
 *                     and loaded 0x80000000 lower, at 0x40081000.
 *   0x00100000        the user program, linked at its virtual address and
 *                     loaded at a 1 MB aligned physical address, because
 *                     milestone 4 maps it with 1 MB sections; its stack is
 *                     the next section. The kernel's image must stay below.
 */

ENTRY(_start)

KVA_OFFSET = 0x80000000;          /* kernel VA = PA | KVA_OFFSET */

PHDRS
{
    boot  PT_LOAD FLAGS(5);      /* R-X, physical = virtual */
    text  PT_LOAD FLAGS(5);      /* R-X, high half */
    data  PT_LOAD FLAGS(6);      /* RW- */
    user  PT_LOAD FLAGS(7);      /* RWX: the user program is data to the kernel */
}

SECTIONS
{
    .text.boot 0x40080000 : {
        KEEP(*(.text.boot))
    } :boot

    . = 0xc0081000;

    .text : AT(ADDR(.text) - KVA_OFFSET) {
        *(.text*)
    } :text

    .rodata : AT(ADDR(.rodata) - KVA_OFFSET) {
        *(.rodata*)
    } :text

    .data : AT(ADDR(.data) - KVA_OFFSET) {
        *(.data*)
    } :data

    .bss (NOLOAD) : {
        _sbss = .;
        *(.bss*)
        *(COMMON)
        . = ALIGN(8);
        _ebss = .;
    } :data

    /* The user program: code and data in two sections named so the kernel's
     * *(.text*) and *(.data*) rules do not claim them, both linked at its
     * virtual address and loaded at a 1 MB boundary so one section maps it.
     * The program's code has a run-time address only it can reach; to the
     * kernel the whole range is just bytes. */
    .user.text 0x00100000 : AT(0x40100000) {
        __user_text = .;
        KEEP(*(.user.text))
        KEEP(*(.user.text.*))
    } :user

    .user.data 0x00100000 + SIZEOF(.user.text) : AT(0x40100000 + SIZEOF(.user.text)) {
        KEEP(*(.user.data))
        KEEP(*(.user.data.*))
        KEEP(*(.user.rodata))
        KEEP(*(.user.rodata.*))
        . = ALIGN(8);
        __user_text_end = .;
    } :user

    __user_text_pa = 0x40100000;

    /* One section of stack above the program; nothing to load. */
    .user_stack 0x00200000 (NOLOAD) : AT(0x40200000) {
        . += 0x100000;
        __user_stack_top = .;
    }

    /DISCARD/ : {
        *(.ARM.exidx*)
        *(.ARM.attributes)
        *(.comment)
    }

    ASSERT(_ebss - KVA_OFFSET <= 0x40100000, "kernel image overlaps the user program's load address")
    ASSERT(__user_text_end - __user_text <= 0x100000, "user program larger than its section")
}
