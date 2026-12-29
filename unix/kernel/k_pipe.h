/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * A pipe: a byte queue between two descriptors. One end writes, the
 * other reads, first byte in first byte out; the bytes wait in a ring
 * buffer of K_PIPE_BYTES in the kernel. Nothing else: a pipe is a vnode
 * with a read function and a write function (k_vfs.h) whose file system
 * is this file, so the rest of the kernel needs no pipe case at all.
 *
 * A read on an empty pipe waits (k_proc_block) until a write puts bytes
 * in or the last write end is closed (then it returns 0: the end of
 * the file); a write on a full one waits until a read makes room, and
 * returns -1 when no read end is open (a broken pipe). The pipe counts
 * its open ends through the vnode's opened and closed hooks (k_file.c).
 *
 * Not yet: a write that would wait puts nothing in (all of it or a
 * wait), and a write of more than K_PIPE_BYTES is refused rather than
 * waited for (docs/HISTORY.md).
 */

#pragma once

#include <stdbool.h>

#include <unix/kernel/k_vfs.h>

#define K_PIPE_BYTES 64u
#define K_PIPE_MAX 4u

/* Makes a pipe and fills *rd with its read end and *wr with its write
 * end; false when no pipe is free. The ends are file vnodes for
 * k_file_open_vnode; open both, since a pipe whose other end nobody
 * holds is at its end (a read returns 0, a write -1). */
bool k_pipe_create(k_vnode *rd, k_vnode *wr);
