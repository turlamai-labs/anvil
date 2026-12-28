/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * The RAM file system (see k_ramfs.h). Read it in this order: the
 * files, lookup and create, then read and write.
 */

#include <lib/string.h>

#include <kernel/unix/k_ramfs.h>
#include <kernel/unix/k_page.h>
#include <kernel/unix/k_vfs.h>

struct k_ramfs_file {
    bool used;
    char name[K_VFS_NAME_MAX + 1u];
    uint32_t size;
    uint8_t *pages[K_RAMFS_MAX_PAGES];   /* kernel addresses; NULL until used */
};

static struct k_ramfs_file s_files[K_RAMFS_FILES];

static int ramfs_read(const k_vnode *file, uint32_t pos, uint8_t *buf, uint32_t n);
static int ramfs_write(k_vnode *file, uint32_t pos, const uint8_t *buf, uint32_t n);

static struct k_ramfs_file *file_of(const k_vnode *v)
{
    return (struct k_ramfs_file *)v->fs_data;
}

static void vnode_of(k_vnode *out, struct k_ramfs_file *f)
{
    out->kind = K_VNODE_FILE;
    out->name = f->name;
    out->data = NULL;
    out->fs_data = f;
    out->size = f->size;
    out->read = ramfs_read;
    out->write = ramfs_write;
}

static bool ramfs_readdir(const k_vnode *dir, uint32_t index, const char **name)
{
    (void)dir;
    uint32_t i = 0u;
    for (uint32_t f = 0u; f < K_RAMFS_FILES; f++) {
        if (s_files[f].used) {
            if (i == index) {
                *name = s_files[f].name;
                return true;
            }
            i++;
        }
    }
    return false;
}

/* One component, nothing below it: the file system is flat. */
static bool single_name(const char *path)
{
    uint32_t len = (uint32_t)strcspn(path, "/");
    return len > 0u && len <= K_VFS_NAME_MAX && path[len] == '\0';
}

static bool ramfs_lookup(const char *path, k_vnode *out)
{
    if (*path == '\0') {
        /* "/tmp" itself: the files, in slot order. */
        out->kind = K_VNODE_DIR;
        out->name = K_RAMFS_MOUNT;
        out->data = NULL;
        out->fs_data = NULL;
        out->size = 0u;
        out->readdir = ramfs_readdir;
        out->read = NULL;
        out->write = NULL;
        return true;
    }
    if (!single_name(path)) {
        return false;
    }
    for (uint32_t i = 0u; i < K_RAMFS_FILES; i++) {
        if (s_files[i].used && strcmp(s_files[i].name, path) == 0) {
            vnode_of(out, &s_files[i]);
            return true;
        }
    }
    return false;
}

static bool ramfs_create(const char *path, k_vnode *out)
{
    if (!single_name(path)) {
        return false;
    }
    for (uint32_t i = 0u; i < K_RAMFS_FILES; i++) {
        if (s_files[i].used && strcmp(s_files[i].name, path) == 0) {
            return false;   /* there already: not created, not an error for open */
        }
    }
    for (uint32_t i = 0u; i < K_RAMFS_FILES; i++) {
        if (!s_files[i].used) {
            s_files[i].used = true;
            uint32_t len = (uint32_t)strcspn(path, "/");
            memcpy(s_files[i].name, path, len);
            s_files[i].name[len] = '\0';
            s_files[i].size = 0u;
            memset(s_files[i].pages, 0, sizeof(s_files[i].pages));
            vnode_of(out, &s_files[i]);
            return true;
        }
    }
    return false;
}

static int ramfs_read(const k_vnode *file, uint32_t pos, uint8_t *buf, uint32_t n)
{
    struct k_ramfs_file *f = file_of(file);
    if (f == NULL) {
        return -1;
    }
    uint32_t end = pos + n;
    if (end > f->size || end < pos) {
        end = f->size;
    }
    uint32_t done = 0u;
    while (pos < end) {
        uint32_t page = pos / K_PAGE;
        uint32_t off = pos % K_PAGE;
        uint32_t take = K_PAGE - off;
        if (take > end - pos) {
            take = end - pos;
        }
        if (f->pages[page] != NULL) {
            memcpy(buf + done, f->pages[page] + off, take);
        } else {
            memset(buf + done, 0, take);   /* a hole: never written, reads as zero */
        }
        done += take;
        pos += take;
    }
    return (int)done;
}

static int ramfs_write(k_vnode *file, uint32_t pos, const uint8_t *buf, uint32_t n)
{
    struct k_ramfs_file *f = file_of(file);
    if (f == NULL) {
        return -1;
    }
    uint32_t end = pos + n;
    if (end < pos) {
        return -1;
    }
    uint32_t last = (end == 0u) ? 0u : (end - 1u) / K_PAGE;
    if (last >= K_RAMFS_MAX_PAGES) {
        return -1;   /* the file would be too large: nothing written */
    }
    /* The pages the write touches exist before any byte is copied, so a
     * full arena leaves the file as it was. */
    for (uint32_t i = pos / K_PAGE; i <= last; i++) {
        if (f->pages[i] == NULL) {
            f->pages[i] = k_page_kernel_va(k_page_alloc());
        }
    }
    uint32_t done = 0u;
    while (pos < end) {
        uint32_t page = pos / K_PAGE;
        uint32_t off = pos % K_PAGE;
        uint32_t take = K_PAGE - off;
        if (take > end - pos) {
            take = end - pos;
        }
        memcpy(f->pages[page] + off, buf + done, take);
        done += take;
        pos += take;
    }
    if (end > f->size) {
        f->size = end;
        file->size = end;
    }
    return (int)done;
}

void k_ramfs_mount(void)
{
    k_vfs_mount(K_RAMFS_MOUNT, ramfs_lookup, ramfs_create);
}
