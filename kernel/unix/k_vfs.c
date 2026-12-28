/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * Path resolution. The mount table is a short array searched in order;
 * the rest of the path, below the mount point, belongs to the file
 * system that mounted it. The device table is a file system too (the
 * one behind /dev): its root is the table, and it has no directories.
 */

#include <lib/string.h>

#include <kernel/unix/k_vfs.h>

struct k_mount {
    const char *prefix;
    k_vfs_lookup_fn lookup;
};

static struct k_mount s_mounts[K_MAX_MOUNTS];

static bool dev_readdir(const k_vnode *dir, uint32_t index, const char **name)
{
    (void)dir;
    *name = k_dev_name(index);
    return *name != NULL;
}

static bool dev_lookup(const char *path, k_vnode *out)
{
    if (*path == '\0') {
        /* "/dev" itself: the table, listed in registration order. */
        out->kind = K_VNODE_DIR;
        out->name = "dev";
        out->data = NULL;
        out->size = 0u;
        out->readdir = dev_readdir;
        return true;
    }
    /* One name, nothing below it: a device has no entries. */
    if (path[strcspn(path, "/")] != '\0') {
        return false;
    }
    const struct k_dev *dev = k_dev_find(path);
    if (dev == NULL) {
        return false;
    }
    out->kind = K_VNODE_DEV;
    out->name = dev->name;
    out->dev = dev;
    out->readdir = NULL;
    return true;
}

bool k_vfs_mount(const char *prefix, k_vfs_lookup_fn lookup)
{
    for (unsigned i = 0; i < K_MAX_MOUNTS; i++) {
        if (s_mounts[i].prefix != NULL && strcmp(s_mounts[i].prefix, prefix) == 0) {
            return false;
        }
    }
    for (unsigned i = 0; i < K_MAX_MOUNTS; i++) {
        if (s_mounts[i].prefix == NULL) {
            s_mounts[i].prefix = prefix;
            s_mounts[i].lookup = lookup;
            return true;
        }
    }
    return false;
}

/* The grammar of the part below the mount point: components of 1 to
 * K_VFS_NAME_MAX characters separated by one '/', none of them "." or
 * ".." (those are not names here; they would need a parent). "" is the
 * mount point itself. */
static bool components_ok(const char *path)
{
    const char *p = path;
    if (*p == '\0') {
        return true;
    }
    for (;;) {
        const char *start = p;
        while (*p != '\0' && *p != '/') {
            p++;
        }
        uint32_t len = (uint32_t)(p - start);
        if (len == 0u || len > K_VFS_NAME_MAX) {
            return false;
        }
        if (len <= 2u && start[0] == '.' && (len == 1u || start[1] == '.')) {
            return false;
        }
        if (*p == '\0') {
            return true;
        }
        p++;   /* past the '/' */
    }
}

bool k_vfs_lookup(const char *path, k_vnode *out)
{
    if (path == NULL || path[0] != '/') {
        return false;
    }
    /* Split at the first '/': the mount point and the rest. */
    const char *p = path + 1;
    uint32_t prefix_len = 0u;
    while (p[prefix_len] != '\0' && p[prefix_len] != '/') {
        prefix_len++;
    }
    if (prefix_len == 0u || prefix_len > K_VFS_NAME_MAX) {
        return false;
    }
    const char *rest = p + prefix_len;
    if (*rest == '/') {
        rest++;
    }
    if (!components_ok(rest)) {
        return false;
    }
    char prefix[K_VFS_NAME_MAX + 1u];
    memcpy(prefix, p, prefix_len);
    prefix[prefix_len] = '\0';
    for (unsigned i = 0; i < K_MAX_MOUNTS; i++) {
        if (s_mounts[i].prefix != NULL && strcmp(s_mounts[i].prefix, prefix) == 0) {
            out->kind = K_VNODE_NONE;
            out->readdir = NULL;
            return s_mounts[i].lookup(rest, out);
        }
    }
    return false;
}

bool k_vfs_readdir(const k_vnode *dir, uint32_t index, const char **name)
{
    if (dir->kind != K_VNODE_DIR || dir->readdir == NULL) {
        return false;
    }
    return dir->readdir(dir, index, name);
}

void k_vfs_mount_dev(void)
{
    k_vfs_mount("dev", dev_lookup);
}
