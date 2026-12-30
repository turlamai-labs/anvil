/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * POSIX file control flags (fcntl.h), for the programs of the unix
 * profile. The layer (unix/compat/posix) is headers only: every function is
 * a static inline wrapper on one system call, with C types around it,
 * so the kernel's ABI (hal/user.h and the K_SYS_* numbers) stays what
 * it is and a program that wants the raw calls keeps them.
 *
 * The flags are the kernel's own values (k_file.h), so the kernel does
 * not translate: O_WRONLY is K_OPEN_WRONLY.
 */

#pragma once

#include <unix/kernel/k_file.h>

#define O_RDONLY K_OPEN_RDONLY
#define O_WRONLY K_OPEN_WRONLY
#define O_RDWR K_OPEN_RDWR
#define O_CREAT K_OPEN_CREAT
#define O_TRUNC K_OPEN_TRUNC
#define O_APPEND K_OPEN_APPEND
