/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * Mounting at run time (sys/mount.h), for the programs of the unix
 * profile. A subset, with the subset written here:
 *
 *   mount     a second name for a file system
 *   umount    takes a name away
 *
 * A mount point is "/" and one name (/tmp, /disk). mount gives the
 * file system at `source` a second mount point, `target`: the two
 * names answer the same files, and what one writes the other reads.
 * A file system is made once, at boot (the image at /bin, the RAM
 * file system at /tmp, the devices at /dev, the disk at /disk): there
 * is no call that makes one on a device. umount takes the name away;
 * a descriptor still open on a file of that file system keeps it
 * mounted (-1, EBUSY). errno (errno.h) says EINVAL for a path that is
 * not a mount point, ENOENT when nothing is mounted at source or
 * target, EBUSY when target is mounted, ENFILE when the table is full.
 */

#pragma once

#include <hal/user.h>
#include <unix/kernel/k_proc.h>

static inline int mount(const char *source, const char *target)
{
    return (int)hal_user_syscall(K_SYS_MOUNT, (uint32_t)source, (uint32_t)target, 0u);
}

static inline int umount(const char *target)
{
    return (int)hal_user_syscall(K_SYS_UMOUNT, (uint32_t)target, 0u, 0u);
}
