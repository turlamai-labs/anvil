/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * The page cache (k_cache.h).
 */

#include <inttypes.h>

#include <hal/hal.h>
#include <lib/string.h>

#include <unix/kernel/k_cache.h>
#include <unix/kernel/k_page.h>

struct k_cache_page {
    k_vfs_read_fn read;   /* the file system's read function: half of the file's name */
    void *fs_data;        /* the file system's own handle: the other half */
    uint32_t index;       /* which page of the file (the offset divided by the page size) */
    uint32_t page;        /* the arena page holding it; the cache's reference is one */
    bool used;
};

static struct k_cache_page s_cache[K_CACHE_PAGES];
static uint32_t s_cursor;      /* where the search for a free page starts */
static uint32_t s_filled, s_hits, s_evicted;

bool k_cacheable(const k_vnode *file)
{
    return file->kind == K_VNODE_FILE && !file->stream && file->read != NULL && file->data == NULL;
}

/* The entry holding that page of that file, NULL for none. */
static struct k_cache_page *cache_find(const k_vnode *file, uint32_t index)
{
    for (unsigned i = 0u; i < K_CACHE_PAGES; i++) {
        struct k_cache_page *e = &s_cache[i];
        if (e->used && e->read == file->read && e->fs_data == file->fs_data && e->index == index) {
            return e;
        }
    }
    return NULL;
}

/* A free entry, or one whose page nobody maps (the cache alone holds it),
 * given back first; NULL when every entry is a page a mapping holds. */
static struct k_cache_page *cache_free(void)
{
    for (unsigned n = 0u; n < K_CACHE_PAGES; n++) {
        struct k_cache_page *e = &s_cache[(s_cursor + n) % K_CACHE_PAGES];
        if (!e->used) {
            s_cursor = (s_cursor + n + 1u) % K_CACHE_PAGES;
            return e;
        }
    }
    for (unsigned n = 0u; n < K_CACHE_PAGES; n++) {
        struct k_cache_page *e = &s_cache[(s_cursor + n) % K_CACHE_PAGES];
        if (k_page_refs(e->page) == 1u) {
            (void)k_page_release(e->page);
            e->used = false;
            s_evicted++;
            s_cursor = (s_cursor + n + 1u) % K_CACHE_PAGES;
            return e;
        }
    }
    return NULL;
}

uint32_t k_cache_page(const k_vnode *file, uint32_t index)
{
    if (!k_cacheable(file)) {
        return 0u;
    }
    struct k_cache_page *e = cache_find(file, index);
    if (e != NULL) {
        s_hits++;
        k_page_share(e->page);
        return e->page;
    }
    e = cache_free();
    if (e == NULL) {
        return 0u;
    }
    uint32_t page = k_page_alloc();
    uint32_t pos = index * K_PAGE;
    uint32_t in_file = (pos < file->size) ? (file->size - pos) : 0u;
    if (in_file > K_PAGE) {
        in_file = K_PAGE;
    }
    if (in_file != 0u &&
        file->read(file, pos, k_page_kernel_va(page), in_file) < 0) {
        (void)k_page_release(page);
        return 0u;
    }
    e->read = file->read;
    e->fs_data = file->fs_data;
    e->index = index;
    e->page = page;
    e->used = true;
    s_filled++;
    k_page_share(page);
    return page;
}

int k_cache_read(const k_vnode *file, uint32_t pos, uint8_t *buf, uint32_t n)
{
    if (!k_cacheable(file)) {
        return -1;
    }
    uint32_t done = 0u;
    while (done < n) {
        uint32_t at = pos + done;
        uint32_t index = at / K_PAGE;
        uint32_t offset = at - index * K_PAGE;
        uint32_t chunk = K_PAGE - offset;
        if (chunk > n - done) {
            chunk = n - done;
        }
        if (at >= file->size) {
            break;   /* the file ends here: a read gives what there is */
        }
        if (chunk > file->size - at) {
            chunk = file->size - at;   /* not past the end of the file */
        }
        uint32_t page = k_cache_page(file, index);
        if (page == 0u) {
            /* No room: this part is read through the vnode directly. */
            int got = file->read(file, at, buf + done, chunk);
            if (got <= 0) {
                break;
            }
            done += (uint32_t)got;
            continue;
        }
        memcpy(buf + done, (const uint8_t *)k_page_kernel_va(page) + offset, chunk);
        (void)k_page_release(page);
        done += chunk;
    }
    return (int)done;
}

int k_cache_write(k_vnode *file, uint32_t pos, const uint8_t *buf, uint32_t n)
{
    if (!k_cacheable(file)) {
        return -1;
    }
    int wrote = file->write == NULL ? -1 : file->write(file, pos, buf, n);
    if (wrote <= 0) {
        return wrote;
    }
    uint32_t done = 0u;
    while (done < (uint32_t)wrote) {
        uint32_t at = pos + done;
        uint32_t index = at / K_PAGE;
        uint32_t offset = at - index * K_PAGE;
        uint32_t chunk = K_PAGE - offset;
        if (chunk > (uint32_t)wrote - done) {
            chunk = (uint32_t)wrote - done;
        }
        struct k_cache_page *e = cache_find(file, index);
        if (e != NULL) {
            memcpy((uint8_t *)k_page_kernel_va(e->page) + offset, buf + done, chunk);
        }
        done += chunk;
    }
    return wrote;
}

void k_cache_drop(const k_vnode *file)
{
    for (unsigned i = 0u; i < K_CACHE_PAGES; i++) {
        struct k_cache_page *e = &s_cache[i];
        if (e->used && e->read == file->read && e->fs_data == file->fs_data) {
            if (k_page_refs(e->page) == 1u) {
                (void)k_page_release(e->page);
            }
            e->used = false;
        }
    }
}

void k_cache_stats(uint32_t *filled, uint32_t *hits, uint32_t *evicted)
{
    *filled = s_filled;
    *hits = s_hits;
    *evicted = s_evicted;
}
