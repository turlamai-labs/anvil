/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * ELF loader for the unix profile. The kernel knows nothing about a
 * program but its file: this reads the ELF header and the program
 * headers of a 32-bit little-endian ARM executable, checks that the file
 * says of itself what the kernel needs (type, machine, segments inside
 * the file), and hands each loadable segment to the caller, who maps
 * memory for it and copies the bytes.
 *
 * The kernel does not link programs any more (ADR 0004): a program is an
 * ELF, linked at the virtual addresses it will run at by its own linker
 * script (unix/boards/virt/user.ld for the QEMU virt board).
 */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* What the loader found. `bytes` is the sum of the segments' file sizes:
 * what had to be copied. */
typedef struct k_elf_info {
    uint32_t entry;
    unsigned segments;
    uint32_t bytes;
} k_elf_info;

/* Called once per loadable segment, in file order. `va` is the virtual
 * address the segment is linked at, `src` its bytes in the file
 * (`filesz` long), and the segment occupies `memsz` bytes at run time:
 * the part beyond the file size is .bss and the kernel zeroes it.
 * Return false to stop loading. */
typedef bool (*k_elf_segment_fn)(void *ctx, uint32_t va, const uint8_t *src, uint32_t filesz,
                                  uint32_t memsz);

/* Checks that `image` (`size` bytes) is an ELF k_elf_load would load: a
 * 32-bit little-endian ARM executable whose every segment lies inside
 * the file. Fills `info` (may be NULL) with the entry and the segment
 * counts; prints why not and returns false otherwise. */
bool k_elf_check(const uint8_t *image, size_t size, k_elf_info *info);

/* Checks the image (k_elf_check), then loads it through `segment`.
 * Returns false when the check fails or a segment callback returns
 * false. */
bool k_elf_load(const uint8_t *image, size_t size, k_elf_segment_fn segment, void *ctx,
                k_elf_info *info);
