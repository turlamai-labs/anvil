/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * Linker script for QEMU's `virt` machine (32-bit). RAM starts at
 * 0x40000000; QEMU loads the ELF at the physical addresses (LMA) and
 * starts core 0 at the entry point, which is in .text.boot.
 *
 * Two address ranges, one rule (hal/mmu.h): the kernel's virtual address
 * of anything in RAM is its physical address with bit 31 set.
 *
 *   0x40080000        .text.boot, linked at its load address: it runs with
 *                     the MMU off, builds the bootstrap table, enables
 *                     translation and jumps into the kernel's high half.
 *   0xc0081000        the kernel (text, rodata, data, bss), linked here
 *                     and loaded 0x80000000 lower, at 0x40081000.
 *
 * User programs are no longer part of this image (milestone 6): each is
 * an ELF of its own (unix/boards/virt/user.ld), carried inside the kernel as
 * bytes and loaded by unix/kernel/k_elf.c into sections the kernel maps
 * for it. The arena the kernel fills from starts at 0x41000000, so the
 * kernel's image must stay below.
 */

ENTRY(_start)

KVA_OFFSET = 0x80000000;          /* kernel VA = PA | KVA_OFFSET */

PHDRS
{
    boot  PT_LOAD FLAGS(5);      /* R-X, physical = virtual */
    text  PT_LOAD FLAGS(5);      /* R-X, high half */
    data  PT_LOAD FLAGS(6);      /* RW- */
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

    /DISCARD/ : {
        *(.ARM.exidx*)
        *(.ARM.attributes)
        *(.comment)
    }

    ASSERT(_ebss - KVA_OFFSET <= 0x41000000, "kernel image overlaps the user program arena")
}
