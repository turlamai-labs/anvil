/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * The user program of the unix profile. The build tool links it as an
 * ELF of its own (boards/virt/user.ld) and hands the bytes to the kernel,
 * which loads it (kernel/unix/k_elf.c) into a process (k_proc.c). Nothing
 * of the program is inside the kernel image; the kernel knows only its
 * file, its exit code and the fact that it forked.
 *
 * The program can do exactly three things: compute, trap, and fork. The
 * trap is hal_user_syscall (hal/user.h), the one instruction of the
 * kernel's ABI that lives in user code. The kernel's side is
 * hal_user_syscall_handler in main.c, which hands fork and wait to the
 * process table.
 *
 * With arg == 0 it also tries to read the kernel, which is what the
 * lesson is about: the read faults, and the kernel gets a precise report
 * with the address instead of a corrupted kernel. With arg == 1 it
 * forks: the child changes its copy of the data and exits with 7; the
 * parent waits for that code and exits with it.
 */

#include <stdint.h>

#include <hal/user.h>
#include <kernel/unix/k_proc.h>

#define SYS_WRITE 1u
#define SYS_REPORT 2u

#define KERNEL_TEXT 0xc0081000u

static const char g_greeting[] = "hello from user mode\n";
static const char g_child[] = "hello from the child\n";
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
    uint32_t pid = hal_user_syscall(K_SYS_FORK, 0u, 0u, 0u);
    if (pid == 0u) {
        /* The child: its own copy of the data, on its own pages. */
        hal_user_syscall(SYS_WRITE, (uint32_t)g_child, (uint32_t)(sizeof(g_child) - 1u), 0u);
        g_own = g_own + 100u;
        hal_user_syscall(SYS_REPORT, g_own, 0u, 0u);
        hal_user_syscall(HAL_SYS_EXIT, 7u, 0u, 0u);
    }
    /* The parent: its copy is unchanged; it waits for the child's code. */
    hal_user_syscall(SYS_REPORT, g_own, 0u, 0u);
    uint32_t code = hal_user_syscall(K_SYS_WAIT, pid, 0u, 0u);
    hal_user_syscall(HAL_SYS_EXIT, code, 0u, 0u);
    for (;;) {
    }
}
