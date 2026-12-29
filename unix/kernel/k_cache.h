/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * The page cache. A file's page, once read, is kept: the next read of
 * it, through a descriptor, by the program loader, or by a mapping
 * (k_proc.c, fmap_fill), is a copy out of the cache, and a mapping maps
 * the cache's own page, so what a descriptor writes is what a mapping
 * reads. Without it a program run twice is read from the disk twice,
 * and a file mapped by two processes is read twice.
 *
 * What it is: K_CACHE_PAGES pages, each with the file and the page it
 * holds. A file is named the way the file layer names it (k_file.c):
 * the pair of its read function and the file system's own handle
 * (fs_data), which for the disk file system is the inode number. The
 * policy is the simplest one that is always right: read on a miss
 * (the whole page through the vnode, the rest of the page zero past
 * the end of the file), write through (a write updates the cached page
 * and the file, in that order: a crash loses nothing the file did not
 * get), and evict any page nobody maps when the cache is full. There
 * are no dirty pages here: the only pages changed without going through
 * the vnode are a shared mapping's, and those are written back by the
 * mapping (k_proc.c) as before.
 *
 * A file's pages are forgotten when it is made empty or removed
 * (k_cache_drop): the inode number may be given to a new file, whose
 * pages must not be the old ones. A page a mapping still holds goes on
 * under the mapping, out of the cache.
 */

#pragma once

#include <stdbool.h>
#include <stdint.h>

#include <unix/kernel/k_vfs.h>

#define K_CACHE_PAGES 32u

/* A file the cache can hold: a file read through a function, not a
 * stream (a pipe has no position), whose bytes are not in place (a ROM
 * file is read from where it is: there is nothing to save a copy of). */
bool k_cacheable(const k_vnode *file);

/* The cache's page for page `index` of the file, read in on a miss (the
 * whole page, as far as the file goes, zero after). The caller holds one
 * more reference to it (k_page_share) and gives it back with
 * k_page_release. 0 when the file cannot be read or the cache is full of
 * pages that are mapped: the caller reads without the cache then. */
uint32_t k_cache_page(const k_vnode *file, uint32_t index);

/* Reads n bytes at `pos` of the file into `buf` through the cache;
 * false when the file is not cacheable (the caller reads it through the
 * vnode). Returns how many bytes were read, as a read of the vnode does:
 * what there is of the file up to its end. */
int k_cache_read(const k_vnode *file, uint32_t pos, uint8_t *buf, uint32_t n);

/* Writes n bytes at `pos` through the file's vnode, then into the
 * cached page if there is one, so a read that follows sees the write.
 * Returns what the vnode's write returned, or -1 when the file is not
 * cacheable (the caller writes through the vnode). */
int k_cache_write(k_vnode *file, uint32_t pos, const uint8_t *buf, uint32_t n);

/* Forgets every cached page of the file (it is made empty, or removed):
 * a page nobody maps is given back, one a mapping holds is only taken
 * out of the cache. */
void k_cache_drop(const k_vnode *file);

/* The counts, for the lesson: pages read in, found in the cache, and
 * given back to make room. */
void k_cache_stats(uint32_t *filled, uint32_t *hits, uint32_t *evicted);
