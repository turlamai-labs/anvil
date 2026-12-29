/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * The copies themselves. The day the kernel catches a fault on a user
 * address, these functions are where that happens: everything that
 * touches user memory goes through them, so the rest of the kernel
 * never has to think about it.
 */

#include <lib/string.h>

#include <kernel/unix/k_proc.h>
#include <kernel/unix/k_user.h>

void k_user_in(uint8_t *dst, uint32_t src, uint32_t n)
{
    memcpy(dst, (const uint8_t *)(uintptr_t)src, n);
}

void k_user_out(uint32_t dst, const uint8_t *src, uint32_t n)
{
    /* A write by the kernel is the program's write: a page it shares
     * with a forked copy is copied first (k_proc.h). */
    k_proc_user_writable(dst, n);
    memcpy((uint8_t *)(uintptr_t)dst, src, n);
}

bool k_user_str(char *dst, uint32_t src, uint32_t max)
{
    const char *s = (const char *)(uintptr_t)src;
    for (uint32_t i = 0; i < max; i++) {
        dst[i] = s[i];
        if (s[i] == '\0') {
            return true;
        }
    }
    dst[max - 1u] = '\0';
    return false;
}
