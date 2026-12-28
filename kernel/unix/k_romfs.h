/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * A read-only file system out of a byte array: the ROM file system. The
 * kernel has no disk yet, so the build tool (tools/build.rkt) packs the
 * user programs into one image that is linked into the kernel, and this
 * file system reads that image. The image is what a disk would hold;
 * nothing here knows it came from the build.
 *
 * The format is a sequence of records, each 4-byte aligned, all
 * little-endian:
 *
 *   offset  size
 *   0       2     magic "KR"
 *   2       2     length of the name, NUL included
 *   4       4     size of the file
 *   8       N     the name, NUL-terminated, padded to a multiple of 4
 *   8 + N   size  the file's bytes, padded to a multiple of 4
 *
 * The image ends with a record whose name length and size are both 0.
 * The image is read in place: a vnode points into it, so the kernel
 * copies nothing until a read asks for bytes. There is no directory, no
 * owner, no times: a name and bytes are all a program needs to be run.
 */

#pragma once

#include <stdbool.h>
#include <stdint.h>

#define K_ROMFS_MAGIC0 'K'
#define K_ROMFS_MAGIC1 'R'
#define K_ROMFS_MOUNT "bin"

/* Mounts the image at "/bin". False when the image does not start with
 * a record (a bad magic) or the mount table is full. */
bool k_romfs_mount(const uint8_t *image, uint32_t size);
