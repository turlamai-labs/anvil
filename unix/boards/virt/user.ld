/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * Linker script for a user program of the unix profile (32-bit ARM,
 * QEMU `virt`). The program is an ordinary executable ELF: linked at the
 * virtual addresses it will run at, with nothing but its own code and
 * data. The kernel (unix/kernel/k_elf.c) reads the program headers,
 * maps one 1 MB section per segment and copies the file bytes in.
 *
 *   0x00100000        text, rodata and data, in one section
 *   0x00100000+      The stack is the next section up, mapped by the kernel;
 *                     nothing of it is in the file.
 */

ENTRY(user_main)

SECTIONS
{
    . = 0x00100000;

    .text : {
        *(.text .text.*)
    }

    .rodata : ALIGN(8) {
        *(.rodata .rodata.*)
    }

    .data : ALIGN(8) {
        *(.data .data.*)
    }

    .bss (NOLOAD) : ALIGN(8) {
        _sbss = .;
        *(.bss .bss.*)
        *(COMMON)
        . = ALIGN(8);
        _ebss = .;
    }

    /DISCARD/ : {
        *(.ARM.exidx*)
        *(.ARM.attributes)
        *(.comment)
    }

    ASSERT(_ebss - 0x00100000 <= 0x100000, "user program larger than its section")
}
