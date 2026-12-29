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
 * address the segment is linked at and `file_off` where its bytes are in
 * the file (`filesz` long); the segment occupies `memsz` bytes at run
 * time: the part beyond the file size is .bss and the kernel zeroes it.
 * `src` is the segment's bytes in memory when the whole image is
 * (k_elf_load), NULL when the file is read through a reader
 * (k_elf_load_file): the caller then takes the bytes from `file_off`.
 * Return false to stop loading. */
typedef bool (*k_elf_segment_fn)(void *ctx, uint32_t va, uint32_t file_off, const uint8_t *src,
                                  uint32_t filesz, uint32_t memsz);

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

/* Reads up to `n` bytes of the program at `off` into `buf` (a kernel
 * buffer); returns the number read, 0 at the end of the file, -1 on an
 * error. The same contract as a vnode's read function (k_vfs.h). */
typedef int (*k_elf_read_fn)(void *ctx, uint32_t off, uint8_t *buf, uint32_t n);

/* The same check for a program that is not in memory: the headers (the
 * ELF header and the program headers, which must fit in one page) are
 * read through `read`, and the check is made on them and on `size`. */
bool k_elf_check_file(k_elf_read_fn read, void *rctx, uint32_t size, k_elf_info *info);

/* Loads a program read through `read` (`size` bytes long): the headers
 * through `read` into one page, then every loadable segment through
 * `segment`, with `src` NULL and `file_off` set. False when the check
 * fails or a segment callback returns false. */
bool k_elf_load_file(k_elf_read_fn read, void *rctx, uint32_t size, k_elf_segment_fn segment,
                     void *ctx, k_elf_info *info);
