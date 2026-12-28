/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * The user program's side of a system call. Included by user programs
 * (examples/unix/user_hello.c); the kernel never calls these.
 *
 * This is the one place outside hal/arm-a with a CPU instruction in it,
 * and the reason it is a header: the trap instruction has to be in the
 * user program's own code, because user code cannot call into the kernel
 * (the kernel's pages are privileged). A libc would hold the same
 * function; here it is the HAL's, so that the kernel and the program
 * agree on the registers.
 *
 * Register convention (ARM AAPCS): r0 is the number, r1 to r3 the
 * arguments, and the kernel puts the result back in r0. The kernel side
 * is hal_svc_entry in hal/arm-a/arm-a.c, which calls the kernel's
 * hal_user_syscall_handler with the frame's r0 to r3.
 */

#pragma once

#include <stdint.h>

/* System call numbers. 0 is exit and is handled by the HAL (the program
 * does not continue after it); the rest belong to the kernel. */
#define HAL_SYS_EXIT 0u

static inline uint32_t hal_user_syscall(uint32_t nr, uint32_t a0, uint32_t a1, uint32_t a2)
{
    /* Fixed registers, because the kernel reads the trap frame's r0-r3. */
    register uint32_t r0 __asm__("r0") = nr;
    register uint32_t r1 __asm__("r1") = a0;
    register uint32_t r2 __asm__("r2") = a1;
    register uint32_t r3 __asm__("r3") = a2;
    /* Volatile, or a call whose result is unused is deleted entirely. */
    __asm__ volatile("svc #0"
                     : "+r"(r0)
                     : "r"(r1), "r"(r2), "r"(r3)
                     : "memory");
    return r0;
}
