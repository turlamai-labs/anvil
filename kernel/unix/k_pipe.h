/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * A pipe: a byte queue between two descriptors. One end writes, the
 * other reads, first byte in first byte out; the bytes wait in a ring
 * buffer of K_PIPE_BYTES in the kernel. Nothing else: a pipe is a vnode
 * with a read function and a write function (k_vfs.h) whose file system
 * is this file, so the rest of the kernel needs no pipe case at all.
 *
 * Not yet: blocking. A read on an empty pipe and a write on a full one
 * return -1 here and then, where Unix would make the process wait until
 * the other side has made room or data (docs/HISTORY.md). There is no
 * end-of-file either: a writer that closes does not tell the reader.
 */

#pragma once

#include <stdbool.h>

#include <kernel/unix/k_vfs.h>

#define K_PIPE_BYTES 64u
#define K_PIPE_MAX 4u

/* Makes a pipe and fills *rd with its read end and *wr with its write
 * end; false when no pipe is free. The ends are file vnodes for
 * k_file_open_vnode. */
bool k_pipe_create(k_vnode *rd, k_vnode *wr);
