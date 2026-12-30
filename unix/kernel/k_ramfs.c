/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * A RAM file system: files a program can write, kept in the pages of the
 * arena (k_page.h) and gone when the board is reset. It is mounted at
 * "/tmp" and is deliberately small: K_RAMFS_NODES entries in one
 * table, each a file of up to K_RAMFS_MAX_PAGES pages or a directory.
 * What it teaches is the part a ROM image cannot show: a write goes
 * through the vnode (k_vfs.h), the file grows page by page as it is
 * written, a program on it is loaded through the vnode (k_elf_load_file),
 * and a directory is an entry whose children
 * name it as their parent.
 *
 * An entry is a struct k_ramfs_node: a name, a parent (the index of the
 * entry that holds it; the root is its own parent), and for a file a
 * size and an array of page pointers, each 0 until the file reaches it.
 * A write never moves bytes: it fills the page the position falls in.
 * A directory lists the entries whose parent it is, in table order.
 */

#include <lib/string.h>

#include <unix/kernel/k_ramfs.h>
#include <unix/kernel/k_page.h>
#include <unix/kernel/k_vfs.h>

struct k_ramfs_node {
    bool used;
    bool dir;
    char name[K_VFS_NAME_MAX + 1u];
    uint16_t parent;    /* the index of the entry holding this one */
    uint32_t size;
    uint32_t pages[K_RAMFS_MAX_PAGES];   /* physical addresses; 0 until used */
};

static struct k_ramfs_node s_nodes[K_RAMFS_NODES];

/* The root of the file system: the mount point itself. */
#define RAMFS_ROOT 0u

static int ramfs_read(const k_vnode *file, uint32_t pos, uint8_t *buf, uint32_t n);
static int ramfs_write(k_vnode *file, uint32_t pos, const uint8_t *buf, uint32_t n);
static int ramfs_truncate(k_vnode *file, uint32_t size);
static bool ramfs_readdir(const k_vnode *dir, uint32_t index, const char **name);
static bool ramfs_rename(const char *from, const char *to);

static struct k_ramfs_node *node_of(const k_vnode *v)
{
    return (struct k_ramfs_node *)v->fs_data;
}

/* The node's size (k_vfs_size_fn). */
static uint32_t ramfs_size(const k_vnode *file)
{
    const struct k_ramfs_node *f = node_of(file);
    return f != NULL && !f->dir ? f->size : file->size;
}

static void vnode_of(k_vnode *out, struct k_ramfs_node *n)
{
    k_vnode_init(out, (n == &s_nodes[RAMFS_ROOT]) ? K_RAMFS_MOUNT : n->name);
    out->fs_data = n;
    if (n->dir) {
        out->kind = K_VNODE_DIR;
        out->readdir = ramfs_readdir;
        return;
    }
    out->kind = K_VNODE_FILE;
    out->size = n->size;
    out->read = ramfs_read;
    out->write = ramfs_write;
    out->truncate = ramfs_truncate;
    out->size_fn = ramfs_size;
}

static bool ramfs_readdir(const k_vnode *dir, uint32_t index, const char **name)
{
    const struct k_ramfs_node *d = node_of(dir);
    if (d == NULL) {
        return false;
    }
    uint16_t parent = (uint16_t)(d - s_nodes);
    uint32_t i = 0u;
    for (uint32_t e = 0u; e < K_RAMFS_NODES; e++) {
        if (s_nodes[e].used && e != RAMFS_ROOT && s_nodes[e].parent == parent) {
            if (i == index) {
                *name = s_nodes[e].name;
                return true;
            }
            i++;
        }
    }
    return false;
}

static struct k_ramfs_node *child_of(struct k_ramfs_node *d, const char *name, size_t len)
{
    uint16_t parent = (uint16_t)(d - s_nodes);
    for (uint32_t e = 0u; e < K_RAMFS_NODES; e++) {
        if (s_nodes[e].used && e != RAMFS_ROOT && s_nodes[e].parent == parent &&
            strlen(s_nodes[e].name) == len && memcmp(s_nodes[e].name, name, len) == 0) {
            return &s_nodes[e];
        }
    }
    return NULL;
}

/* The entry a clean path below the mount point names, or NULL. "" is the
 * root. Every component before the last must be a directory. */
static struct k_ramfs_node *walk(const char *path)
{
    struct k_ramfs_node *n = &s_nodes[RAMFS_ROOT];
    const char *p = path;
    while (*p != '\0') {
        while (*p == '/') {
            p++;
        }
        if (*p == '\0') {
            break;
        }
        const char *start = p;
        while (*p != '\0' && *p != '/') {
            p++;
        }
        size_t len = (size_t)(p - start);
        if (len == 1u && start[0] == '.') {
            continue;
        }
        if (!n->dir) {
            return NULL;
        }
        n = child_of(n, start, len);
        if (n == NULL) {
            return NULL;
        }
    }
    return n;
}

/* The directory the last component of the path is in, and that
 * component; NULL when a component before the last is not a directory
 * or the path has no component (the mount point). */
static struct k_ramfs_node *parent_of(const char *path, const char **last, size_t *len)
{
    const char *p = path;
    struct k_ramfs_node *n = &s_nodes[RAMFS_ROOT];
    for (;;) {
        while (*p == '/') {
            p++;
        }
        const char *start = p;
        while (*p != '\0' && *p != '/') {
            p++;
        }
        if (start == p) {
            return NULL;
        }
        const char *q = p;
        while (*q == '/') {
            q++;
        }
        if (*q == '\0') {
            if (!n->dir) {
                return NULL;
            }
            *last = start;
            *len = (size_t)(p - start);
            return n;
        }
        size_t clen = (size_t)(p - start);
        if (!(clen == 1u && start[0] == '.')) {
            if (!n->dir) {
                return NULL;
            }
            n = child_of(n, start, clen);
            if (n == NULL) {
                return NULL;
            }
        }
        p = q;
    }
}

static bool ramfs_lookup(const char *path, k_vnode *out)
{
    struct k_ramfs_node *n = walk(path);
    if (n == NULL) {
        return false;
    }
    vnode_of(out, n);
    return true;
}

/* Makes an entry of `name` (K_VFS_NAME_MAX characters at most) in `dir`;
 * NULL when the table is full, the name is there already or is "." or
 * "..". The caller has checked that dir is a directory. */
static struct k_ramfs_node *make_entry(struct k_ramfs_node *dir, const char *name, size_t len)
{
    if (len == 0u || len > K_VFS_NAME_MAX || child_of(dir, name, len) != NULL) {
        return NULL;
    }
    if ((len == 1u && name[0] == '.') || (len == 2u && name[0] == '.' && name[1] == '.')) {
        return NULL;
    }
    for (uint32_t e = 1u; e < K_RAMFS_NODES; e++) {
        if (!s_nodes[e].used) {
            struct k_ramfs_node *n = &s_nodes[e];
            memset(n, 0, sizeof(*n));
            n->used = true;
            memcpy(n->name, name, len);
            n->name[len] = '\0';
            n->parent = (uint16_t)(dir - s_nodes);
            return n;
        }
    }
    return NULL;
}

static bool ramfs_create(const char *path, k_vnode *out)
{
    const char *last;
    size_t len;
    struct k_ramfs_node *dir = parent_of(path, &last, &len);
    if (dir == NULL) {
        return false;
    }
    struct k_ramfs_node *n = make_entry(dir, last, len);
    if (n == NULL) {
        return false;
    }
    n->dir = false;
    vnode_of(out, n);
    return true;
}

static bool ramfs_mkdir(const char *path)
{
    const char *last;
    size_t len;
    struct k_ramfs_node *dir = parent_of(path, &last, &len);
    if (dir == NULL) {
        return false;
    }
    struct k_ramfs_node *n = make_entry(dir, last, len);
    if (n == NULL) {
        return false;
    }
    n->dir = true;
    return true;
}

static bool ramfs_remove(const char *path, bool directory)
{
    const char *last;
    size_t len;
    struct k_ramfs_node *dir = parent_of(path, &last, &len);
    if (dir == NULL) {
        return false;
    }
    struct k_ramfs_node *n = child_of(dir, last, len);
    if (n == NULL || n->dir != directory) {
        return false;
    }
    if (n->dir) {
        uint16_t parent = (uint16_t)(n - s_nodes);
        for (uint32_t e = 1u; e < K_RAMFS_NODES; e++) {
            if (s_nodes[e].used && s_nodes[e].parent == parent) {
                return false;   /* not empty */
            }
        }
    } else {
        for (uint32_t i = 0u; i < K_RAMFS_MAX_PAGES; i++) {
            if (n->pages[i] != 0u) {
                (void)k_page_release(n->pages[i]);
            }
        }
    }
    memset(n, 0, sizeof(*n));
    return true;
}

/* Moves an entry: the node keeps its pages (and what open descriptors
 * hold), and gets a new parent and name. What `to` names is removed
 * first, by the rules of remove (a directory is replaced by an empty
 * directory alone). */
static bool ramfs_rename(const char *from, const char *to)
{
    const char *flast;
    const char *tlast;
    size_t flen;
    size_t tlen;
    struct k_ramfs_node *fdir = parent_of(from, &flast, &flen);
    struct k_ramfs_node *tdir = parent_of(to, &tlast, &tlen);
    if (fdir == NULL || tdir == NULL || tlen == 0u || tlen > K_VFS_NAME_MAX ||
        (tlen == 1u && tlast[0] == '.') || (tlen == 2u && tlast[0] == '.' && tlast[1] == '.')) {
        return false;
    }
    struct k_ramfs_node *n = child_of(fdir, flast, flen);
    if (n == NULL) {
        return false;
    }
    if (n->dir) {
        /* A directory does not go into itself: the directory of `to`
         * must not be `n` or below it. */
        for (const struct k_ramfs_node *d = tdir;; d = &s_nodes[d->parent]) {
            if (d == n) {
                return false;
            }
            if (d == &s_nodes[RAMFS_ROOT]) {
                break;
            }
        }
    }
    struct k_ramfs_node *t = child_of(tdir, tlast, tlen);
    if (t == n) {
        return true;
    }
    if (t != NULL) {
        if (t->dir != n->dir) {
            return false;
        }
        if (t->dir) {
            uint16_t parent = (uint16_t)(t - s_nodes);
            for (uint32_t e = 1u; e < K_RAMFS_NODES; e++) {
                if (s_nodes[e].used && s_nodes[e].parent == parent) {
                    return false;   /* not empty */
                }
            }
        } else {
            for (uint32_t i = 0u; i < K_RAMFS_MAX_PAGES; i++) {
                if (t->pages[i] != 0u) {
                    (void)k_page_release(t->pages[i]);
                }
            }
        }
        memset(t, 0, sizeof(*t));
    }
    n->parent = (uint16_t)(tdir - s_nodes);
    size_t copy = tlen < K_VFS_NAME_MAX ? tlen : K_VFS_NAME_MAX;
    memcpy(n->name, tlast, copy);
    n->name[copy] = '\0';
    return true;
}

static int ramfs_read(const k_vnode *file, uint32_t pos, uint8_t *buf, uint32_t n)
{
    struct k_ramfs_node *f = node_of(file);
    if (f == NULL || f->dir) {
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
        if (f->pages[page] != 0u) {
            memcpy(buf + done, k_page_kernel_va(f->pages[page]) + off, take);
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
    struct k_ramfs_node *f = node_of(file);
    if (f == NULL || f->dir) {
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
        if (f->pages[i] == 0u) {
            f->pages[i] = k_page_alloc();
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
        memcpy(k_page_kernel_va(f->pages[page]) + off, buf + done, take);
        done += take;
        pos += take;
    }
    if (end > f->size) {
        f->size = end;
        file->size = end;
    }
    return (int)done;
}

static int ramfs_truncate(k_vnode *file, uint32_t size)
{
    struct k_ramfs_node *f = node_of(file);
    if (f == NULL || f->dir || size > K_RAMFS_MAX_PAGES * K_PAGE) {
        return -1;
    }
    uint32_t keep = (size + K_PAGE - 1u) / K_PAGE;
    for (uint32_t i = keep; i < K_RAMFS_MAX_PAGES; i++) {
        if (f->pages[i] != 0u) {
            (void)k_page_release(f->pages[i]);
            f->pages[i] = 0u;
        }
    }
    if (size != 0u && (size % K_PAGE) != 0u && f->pages[keep - 1u] != 0u) {
        memset(k_page_kernel_va(f->pages[keep - 1u]) + (size % K_PAGE), 0, K_PAGE - (size % K_PAGE));
    }
    f->size = size;
    file->size = size;
    return 0;
}

void k_ramfs_mount(void)
{
    memset(s_nodes, 0, sizeof(s_nodes));
    s_nodes[RAMFS_ROOT].used = true;
    s_nodes[RAMFS_ROOT].dir = true;
    s_nodes[RAMFS_ROOT].parent = RAMFS_ROOT;
    strcpy(s_nodes[RAMFS_ROOT].name, K_RAMFS_MOUNT);
    k_vfs_mount(K_RAMFS_MOUNT, ramfs_lookup, ramfs_create, ramfs_mkdir, ramfs_remove, NULL,
                ramfs_rename, NULL);
}
