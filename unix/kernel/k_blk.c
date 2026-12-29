/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * The block device table and the vnode functions over it. The table is an
 * array and a linear search, like the device table (k_dev.c).
 *
 * The vnode functions are the one place a sector is a unit: a read at a
 * position that is not a multiple of the sector size reads the sector it
 * is in, and copies the part asked for; a write reads the sector first,
 * changes the bytes asked for and writes the sector back.
 *
 * The sector buffer is one for the whole kernel, so a request runs from
 * start to end with interrupts masked: nothing can switch to another
 * process in the middle of it. That is the simple answer, and it holds
 * for the devices this runs on, which answer a sector in microseconds;
 * a real disk that takes milliseconds needs the other answer, a wait
 * queue and an interrupt at the end of the request.
 */

#include <hal/hal.h>
#include <lib/string.h>

#include <unix/kernel/k_blk.h>
#include <unix/kernel/k_vfs.h>

static const struct k_blk *s_blks[K_MAX_BLKS];
/* One sector the vnode functions assemble a partial write in. */
static uint8_t s_sector[K_BLK_SECTOR];

bool k_blk_register(const struct k_blk *blk)
{
    if (k_blk_find(blk->name) != NULL) {
        return false;
    }
    for (unsigned i = 0; i < K_MAX_BLKS; i++) {
        if (s_blks[i] == NULL) {
            s_blks[i] = blk;
            return true;
        }
    }
    return false;
}

const struct k_blk *k_blk_find(const char *name)
{
    for (unsigned i = 0; i < K_MAX_BLKS; i++) {
        if (s_blks[i] != NULL && strcmp(s_blks[i]->name, name) == 0) {
            return s_blks[i];
        }
    }
    return NULL;
}

const char *k_blk_name(unsigned index)
{
    if (index >= K_MAX_BLKS || s_blks[index] == NULL) {
        return NULL;
    }
    return s_blks[index]->name;
}

/* Moves the bytes [pos, pos + n) of the medium into or out of buf through
 * whole sectors (`writing` says which). Returns how many bytes it moved:
 * fewer than n when the medium ends first, 0 at its end, -1 (or the bytes
 * moved before the error) when the medium answers with an error. */
static int blk_move(const struct k_blk *blk, uint32_t pos, uint8_t *buf, uint32_t n, bool writing)
{
    uint32_t end = blk->sectors * K_BLK_SECTOR;
    if (pos >= end) {
        return writing ? -1 : 0;
    }
    if (n > end - pos) {
        n = end - pos;   /* the medium ends before the request does */
    }
    uint32_t done = 0u;
    bool masked = hal_irq_enabled();
    if (masked) {
        hal_irq_disable();
    }
    bool failed = false;
    while (done < n && !failed) {
        uint32_t sector = (pos + done) / K_BLK_SECTOR;
        uint32_t off = (pos + done) % K_BLK_SECTOR;
        uint32_t take = K_BLK_SECTOR - off;
        if (take > n - done) {
            take = n - done;
        }
        if (writing) {
            if (blk->write == NULL) {
                failed = true;
                break;
            }
            /* Part of a sector: the rest of it stays as it is, so the
             * sector is read first and changed in place. */
            if (take != K_BLK_SECTOR && blk->read(sector, s_sector) != 0) {
                failed = true;
                break;
            }
            memcpy(s_sector + off, buf + done, take);
            failed = blk->write(sector, s_sector) != 0;
        } else {
            failed = blk->read(sector, s_sector) != 0;
            if (!failed) {
                memcpy(buf + done, s_sector + off, take);
            }
        }
        if (!failed) {
            done += take;
        }
    }
    if (masked) {
        hal_irq_enable();
    }
    if (failed && done == 0u) {
        return -1;
    }
    return (int)done;
}

int k_blk_vnode_read(const struct k_vnode *file, uint32_t pos, uint8_t *buf, uint32_t n)
{
    if (file->blk == NULL || file->blk->read == NULL) {
        return -1;
    }
    return blk_move(file->blk, pos, buf, n, false);
}

int k_blk_vnode_write(struct k_vnode *file, uint32_t pos, const uint8_t *buf, uint32_t n)
{
    if (file->blk == NULL || file->blk->write == NULL) {
        return -1;
    }
    return blk_move(file->blk, pos, (uint8_t *)buf, n, true);
}
