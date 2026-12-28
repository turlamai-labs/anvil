/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * Character devices for the unix profile. A driver is one struct: a name
 * (what the file is called under /dev) and two functions that move bytes
 * between a kernel buffer and the device. The kernel never talks to a
 * device any other way, so a program's write to the console and the
 * kernel's own k_printf can share one UART without knowing of each other.
 *
 * This is the small beginning of the Linux file_operations idea: one day
 * a device has open, release, poll and ioctl too; each will be a function
 * pointer added here, and a driver that does not need one leaves it
 * NULL and the caller skips it.
 */

#pragma once

#include <stdbool.h>
#include <stdint.h>

struct k_dev {
    const char *name;
    /* Reads up to n bytes into the kernel buffer buf; returns how many it
     * read (0 at end of file, or when there is nothing to read). */
    uint32_t (*read)(uint8_t *buf, uint32_t n);
    /* Writes n bytes from the kernel buffer buf; returns how many it took. */
    uint32_t (*write)(const uint8_t *buf, uint32_t n);
};

#define K_MAX_DEVS 8

/* Puts the device in the table under its name. False when the table is
 * full or the name is taken. */
bool k_dev_register(const struct k_dev *dev);

/* The device with that name, or NULL. */
const struct k_dev *k_dev_find(const char *name);

/* The name of the index-th device, in registration order; NULL past the
 * last one. What listing "/dev" reads (k_vfs.c). */
const char *k_dev_name(unsigned index);
