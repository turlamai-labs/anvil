/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * Freestanding string helpers. GCC may emit calls to memcpy/memset even in
 * freestanding code, so they must exist for the kernel to link.
 */

#include <lib/string.h>

void *memcpy(void *dst, const void *src, size_t n)
{
    unsigned char *d = dst;
    const unsigned char *s = src;
    while (n--) {
        *d++ = *s++;
    }
    return dst;
}

void *memset(void *dst, int c, size_t n)
{
    unsigned char *d = dst;
    while (n--) {
        *d++ = (unsigned char)c;
    }
    return dst;
}

size_t strlen(const char *s)
{
    const char *p = s;
    while (*p != '\0') {
        p++;
    }
    return (size_t)(p - s);
}

int strcmp(const char *s1, const char *s2)
{
    while (*s1 != '\0' && *s1 == *s2) {
        s1++;
        s2++;
    }
    return (int)(unsigned char)*s1 - (int)(unsigned char)*s2;
}

size_t strcspn(const char *s, const char *reject)
{
    const char *p = s;
    while (*p != '\0') {
        for (const char *r = reject; *r != '\0'; r++) {
            if (*p == *r) {
                return (size_t)(p - s);
            }
        }
        p++;
    }
    return (size_t)(p - s);
}
