/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * Lesson 4's user program. It is linked at 0x00100000, a user address, and
 * loaded at a 1 MB aligned physical address (boards/virt/virt.ld), so the
 * kernel can map it with a single section. Everything it has (its string,
 * its variable) sits in its own sections next to its code, because nothing
 * outside it is reachable: the kernel's text and data are privileged.
 *
 * The program can do exactly two things: compute, and trap. The trap is
 * hal_user_syscall (hal/user.h), the one instruction of the kernel's ABI
 * that lives in user code. The kernel's side is hal_user_syscall_handler
 * in main.c.
 *
 * With arg == 0 it also tries to read the kernel, which is what this
 * lesson is about: the read faults, and the kernel gets a precise report
 * with the address instead of a corrupted kernel.
 */

#include <stdint.h>

#include <hal/user.h>

#define SYS_WRITE 1u
#define SYS_REPORT 2u

#define KERNEL_TEXT 0xc0081000u

/* Placed in the program's own sections (boards/virt/virt.ld); `used` keeps
 * them through --gc-sections. */
static const char g_greeting[] __attribute__((section(".user.rodata"), used)) =
    "hello from user mode\n";
static volatile uint32_t g_own __attribute__((section(".user.data"), used)) = 0x1234u;

/* Entry: r0 = arg, from hal_user_enter(). */
__attribute__((section(".user.text"), used, noreturn)) void user_main(uint32_t arg)
{
    hal_user_syscall(SYS_WRITE, (uint32_t)g_greeting, (uint32_t)(sizeof(g_greeting) - 1u), 0u);
    g_own = g_own + 1u;
    hal_user_syscall(SYS_REPORT, g_own, 0u, 0u);
    if (arg == 0u) {
        /* The kernel's text is mapped privileged only: this is a fault. */
        uint32_t stolen = *(volatile uint32_t *)KERNEL_TEXT;
        hal_user_syscall(SYS_REPORT, stolen, 0u, 0u);
    }
    hal_user_syscall(HAL_SYS_EXIT, 42u, 0u, 0u);
    for (;;) {
    }
}
