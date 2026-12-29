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
 *   0       1     magic 'K'
 *   1       1     kind: 'R' a file, 'D' a directory
 *   2       2     length of the name, NUL included
 *   4       4     size of the data
 *   8       N     the name, NUL-terminated, padded to a multiple of 4
 *   8 + N   size  the data, padded to a multiple of 4
 *
 * A file's data is its bytes. A directory's data is a record stream of
 * its own, the entries in the order the build wrote them. Every stream
 * ends with a record of 8 zero bytes. So the image is a directory stream
 * whose directory entries hold streams, which is all a directory is: a
 * file of names. A lookup walks the path one component at a time, each
 * time into the stream of the entry before.
 *
 * The image is read in place: a vnode points into it, so the kernel
 * copies nothing until a read asks for bytes. There is no owner, no
 * times, no "." or ".." entries (the path resolver has no parent yet).
 */

#pragma once

#include <stdbool.h>
#include <stdint.h>

#define K_ROMFS_MAGIC0 'K'
#define K_ROMFS_FILE 'R'
#define K_ROMFS_DIR 'D'
#define K_ROMFS_MOUNT "bin"

/* Mounts the image at "/bin". False when the image does not start with
 * a record (a bad magic) or the mount table is full. */
bool k_romfs_mount(const uint8_t *image, uint32_t size);
