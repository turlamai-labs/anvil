/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * stdio.h, for the unix profile's programs: the one function of the
 * standard's stdio.h that is not stream input and output. (There are no
 * streams here: a program writes with write(2) and reads with read(2),
 * unistd.h.) rename is in stdio.h in POSIX, so it is here.
 */

#pragma once

#include <stdint.h>

#include <hal/user.h>
#include <unix/kernel/k_proc.h>

/* rename: the entry at `from` takes the name `to`, in the same file
 * system; what `to` named before is removed first (a file, or an empty
 * directory when `from` is a directory too). A descriptor that holds the
 * file under its old name keeps holding it. Returns 0, or -1 when the
 * file system refuses (nothing is there, the two are not in one file
 * system, a directory would go into itself) or the new name is a file a
 * descriptor still holds (as unlink refuses: Bellows has no "unlinked
 * but open" file). */
static inline int rename(const char *from, const char *to)
{
    return (int)hal_user_syscall(K_SYS_RENAME, (uint32_t)from, (uint32_t)to, 0u);
}
