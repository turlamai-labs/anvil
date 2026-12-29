/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * Freestanding string helpers. GCC may emit calls to memcpy/memset even in
 * freestanding code, so they must exist for the kernel to link.
 */

#pragma once

#include <stddef.h>

void *memcpy(void *dst, const void *src, size_t n);
void *memset(void *dst, int c, size_t n);
size_t strlen(const char *s);
/* 0 when equal, negative when s1 sorts first, positive otherwise. */
int strcmp(const char *s1, const char *s2);
/* The length of the start of s that has no character of reject. */
size_t strcspn(const char *s, const char *reject);
/* Copies src with its terminator to dst (which must be large enough) and
 * returns dst. */
char *strcpy(char *dst, const char *src);
/* Appends src to the end of dst and returns dst. */
char *strcat(char *dst, const char *src);
/* Compares the first n characters; 0 when equal, otherwise the difference
 * of the first pair that differs. */
int memcmp(const void *s1, const void *s2, size_t n);