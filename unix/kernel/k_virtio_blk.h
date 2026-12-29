/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * The virtio-blk driver: a disk over the virtio-mmio bus, the disk QEMU
 * has (-device virtio-blk-device). k_virtio_blk_init() looks at the
 * virtio-mmio devices the board has (hal_board_virtio_mmio), takes the
 * first one that is a block device, brings it up, and registers it as
 * the block device "vblk" (k_blk.h): the file /dev/vblk.
 */

#pragma once

#include <stdbool.h>
#include <stdint.h>

/* Brings up the first virtio-blk device on the board and registers it as
 * the block device "vblk". Returns how many 512-byte sectors the disk has,
 * or 0 when there is no virtio-blk device or it did not come up. */
uint32_t k_virtio_blk_init(void);
