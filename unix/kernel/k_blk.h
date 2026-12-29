/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * Block devices for the unix profile: disks and flash chips seen as a
 * number of fixed-size sectors one can read and write one at a time. A
 * driver is one struct: a name (what the file is called under /dev),
 * how many sectors the medium has, and two functions that move one
 * sector between a kernel buffer and the medium at a sector number.
 *
 * This is the layer between the drivers and the file systems: a file
 * system (the next milestone's disk file system) asks for sectors and
 * never knows whether they came over virtio, an SD card or a RAM chip.
 * The device also shows as a file under /dev (k_vfs.c), which is how
 * a program can read a disk's bytes the way it reads a file: by position.
 */

#pragma once

#include <stdbool.h>
#include <stdint.h>

#define K_BLK_SECTOR 512u
#define K_MAX_BLKS 2u

struct k_vnode;
struct k_blk {
    const char *name;
    uint32_t sectors;   /* how many K_BLK_SECTOR-sized sectors the medium has */
    /* Reads sector `n` (a whole sector) into buf; 0, or -1 when the medium
     * answers with an error. */
    int (*read)(uint32_t n, uint8_t *buf);
    /* Writes sector `n` from buf; 0, or -1 on an error. NULL for a medium
     * that cannot be written. */
    int (*write)(uint32_t n, const uint8_t *buf);
};

/* Puts the device in the table under its name. False when the table is
 * full or the name is taken. */
bool k_blk_register(const struct k_blk *blk);

/* The device with that name, or NULL. */
const struct k_blk *k_blk_find(const char *name);

/* The name of the index-th device, in registration order; NULL past the
 * last one. */
const char *k_blk_name(unsigned index);

/* The two functions of a block device's vnode under /dev (k_vfs.h): bytes
 * at `pos` of the medium read into, or written from, a kernel buffer, a
 * position being a byte offset from the first sector. A read or write
 * that does not start or end at a sector boundary is served through one
 * sector at a time, so that a write of a few bytes in the middle of a
 * sector changes those bytes alone. */
int k_blk_vnode_read(const struct k_vnode *file, uint32_t pos, uint8_t *buf, uint32_t n);
int k_blk_vnode_write(struct k_vnode *file, uint32_t pos, const uint8_t *buf, uint32_t n);
