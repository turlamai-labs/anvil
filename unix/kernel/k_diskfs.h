/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * A file system on a block device (k_blk.h): the Bellows disk file system,
 * mounted at "/disk" on the virtio-blk disk. It is the first file system
 * here whose bytes outlive the board's power: what a program writes is on
 * the disk, and the next boot reads it back. The build tool makes the
 * image with the same format (tools/build.rkt, build-disk), so the file
 * system is also a contract between two programs written in two
 * languages.
 *
 * The format, in blocks of one sector (K_BLK_SECTOR bytes), all numbers
 * little-endian, 32 bytes to an inode:
 *
 *   block 0        the superblock:
 *                    0   char magic[12]  "BELLOWS-FS1\0\0"
 *                    12  uint32 version   1
 *                    16  uint32 blocks    blocks on the disk
 *                    20  uint32 inodes    inodes in the inode table
 *                    24  uint32 first     the first block after the table
 *                    28  uint32 root      the inode of the root directory
 *                    32  uint32 bitmap    the block holding the block bitmap
 *                    36  uint32 itable    the first block of the inode table
 *                    40  uint32 tblocks   blocks in the inode table
 *   block 1        the block bitmap: bit b set means block b is used
 *   blocks 2..3   the inode table, 32 inodes:
 *                    0   uint16 type     0 free, 1 directory, 2 file
 *                    2   uint16 links
 *                    4   uint32 size     bytes
 *                    8   uint32 direct[5]  the first five blocks of the file
 *                    28  uint32 indirect  a block of 128 block numbers,
 *                                       the sixth block on; 0 when unused
 *   block 4..      data
 *
 * A file is size bytes in its blocks: a block number 0 where the file has
 * never been written is a hole that reads as zeros. A file is at most
 * (5 + 128) blocks. A directory is whole blocks of entries of 20 bytes,
 * 25 to a block, in its direct blocks alone:
 *
 *     0   char name[16]   NUL-padded
 *     16  uint32 inode    0: the entry is free
 *
 * and its size is always a whole number of blocks, however many entries
 * it holds. There are no "." and ".." entries: the kernel resolves those
 * before the file system sees a path (k_vfs.h).
 *
 * What this file system does not do, on purpose: it keeps no cache, so
 * every read and write goes to the block device and a read that is not
 * aligned to a block is a read-modify-write of the block; it writes no
 * journal, so a reset in the middle of a write can leave the disk
 * inconsistent (the bitmap says a block is used and no inode names it, or
 * the other way round); it has one directory block per 25 entries and one
 * indirect block, so a file is at most 68096 bytes and a directory 125
 * entries. Each of these is a chapter of its own in a real file system;
 * the format has room for them (version, the superblock's spare bytes).
 */

#pragma once

#include <stdbool.h>
#include <stdint.h>

#include <unix/kernel/k_blk.h>

#define K_DISKFS_MOUNT "disk"
#define K_DISKFS_MAGIC "BELLOWS-FS1"
#define K_DISKFS_VERSION 1u

#define K_DISKFS_INODE_SIZE 32u
#define K_DISKFS_DIRECT 5u
#define K_DISKFS_INDIRECT (K_BLK_SECTOR / sizeof(uint32_t))   /* 128 block numbers */
#define K_DISKFS_MAX_BLOCKS (K_DISKFS_DIRECT + K_DISKFS_INDIRECT)
#define K_DISKFS_MAX_FILE (K_DISKFS_MAX_BLOCKS * K_BLK_SECTOR)   /* 68096 bytes */
#define K_DISKFS_DIRENT_SIZE 20u
#define K_DISKFS_DIRENT_NAME 16u
#define K_DISKFS_DIRENTS_PER_BLOCK (K_BLK_SECTOR / K_DISKFS_DIRENT_SIZE)   /* 25 */
#define K_DISKFS_MAX_DIRENTS (K_DISKFS_DIRECT * K_DISKFS_DIRENTS_PER_BLOCK)   /* 125 */

/* Mounts the file system found on the block device `blk_name` (k_blk_find)
 * at "/disk". False when there is no such device or what is on it is not
 * a Bellows disk file system of this version; otherwise *blocks and
 * *inodes (either may be NULL) tell what the superblock says. */
bool k_diskfs_mount(const char *blk_name, uint32_t *blocks, uint32_t *inodes);
