/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * The user program of the unix profile, milestone 6: an ELF of its own.
 * The build tool links it with boards/virt/user.ld and hands the bytes
 * to the kernel, which loads it (kernel/unix/k_elf.c) into sections it
 * maps for the program. Nothing of the program is inside the kernel
 * image any more; the kernel knows only its file.
 *
 * The program can do exactly two things: compute, and trap. The trap is
 * hal_user_syscall (hal/user.h), the one instruction of the kernel's ABI
 * that lives in user code. The kernel's side is hal_user_syscall_handler
 * in main.c.
 *
 * With arg == 0 it also tries to read the kernel, which is what the
 * lesson is about: the read faults, and the kernel gets a precise report
 * with the address instead of a corrupted kernel.
 */

#include <stdint.h>

#include <hal/user.h>

#define SYS_WRITE 1u
#define SYS_REPORT 2u

#define KERNEL_TEXT 0xc0081000u

static const char g_greeting[] = "hello from user mode\n";
static uint32_t g_own = 0x1234u;          /* .data: in the file */
static uint32_t g_zero;                   /* .bss: the kernel zeroes it */

/* Entry: r0 = arg, from hal_user_enter(). */
__attribute__((noreturn)) void user_main(uint32_t arg)
{
    hal_user_syscall(SYS_WRITE, (uint32_t)g_greeting, (uint32_t)(sizeof(g_greeting) - 1u), 0u);
    g_own = g_own + 1u;
    g_zero = g_own + 1u;
    hal_user_syscall(SYS_REPORT, g_zero, 0u, 0u);
    if (arg == 0u) {
        /* The kernel's text is mapped privileged only: this is a fault. */
        uint32_t stolen = *(volatile uint32_t *)KERNEL_TEXT;
        hal_user_syscall(SYS_REPORT, stolen, 0u, 0u);
    }
    hal_user_syscall(HAL_SYS_EXIT, 42u, 0u, 0u);
    for (;;) {
    }
}
