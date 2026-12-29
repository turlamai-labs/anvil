/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * Copies between user addresses and kernel buffers. While a system call
 * runs, the program's page table is in TTBR0, so a user address
 * translates; this is what the copies rely on. What the kernel does not
 * rely on is anything the program says about the address or the length:
 * every copy is bounded by the kernel (the caller's buffer size), and a
 * string from user space is read at most `max` bytes, never further than
 * the kernel is willing to look.
 *
 * A user address that is unmapped still faults here, and that fault
 * stops the process (the HAL reports it); catching it and failing the
 * call with an error instead comes with the real user-access primitives
 * (a fixup table, as Linux's do). Until then, a bad pointer costs the
 * program its life, not the kernel its memory.
 */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Copies n bytes from the user address src into the kernel buffer dst.
 * The caller bounds n to what dst holds. */
void k_user_in(uint8_t *dst, uint32_t src, uint32_t n);

/* Copies n bytes from the kernel buffer src to the user address dst: a
 * page the program shares since a fork is copied first (k_proc.h). */
void k_user_out(uint32_t dst, const uint8_t *src, uint32_t n);

/* Copies the NUL-terminated string at the user address src into dst (at
 * most max - 1 bytes and a NUL). False when it is longer than that. */
bool k_user_str(char *dst, uint32_t src, uint32_t max);
