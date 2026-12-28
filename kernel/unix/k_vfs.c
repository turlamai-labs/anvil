/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * Path resolution. The mount table is a short array searched in order;
 * the devices are looked up through k_dev_find (the device table is the
 * file system behind /dev, so no lookup function of its own is needed
 * beyond this adapter).
 */

#include <lib/string.h>

#include <kernel/unix/k_vfs.h>

struct k_mount {
    const char *prefix;
    k_vfs_lookup_fn lookup;
};

static struct k_mount s_mounts[K_MAX_MOUNTS];

static bool dev_lookup(const char *name, k_vnode *out)
{
    const struct k_dev *dev = k_dev_find(name);
    if (dev == NULL) {
        return false;
    }
    out->kind = K_VNODE_DEV;
    out->name = dev->name;
    out->dev = dev;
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

bool k_vfs_lookup(const char *path, k_vnode *out)
{
    if (path == NULL || path[0] != '/') {
        return false;
    }
    /* Split at the second '/': the mount point and the name. */
    const char *rest = path + 1;
    while (*rest != '\0' && *rest != '/') {
        rest++;
    }
    uint32_t prefix_len = (uint32_t)(rest - path) - 1u;
    if (prefix_len == 0u || prefix_len > K_VFS_NAME_MAX) {
        return false;
    }
    if (*rest == '/') {
        rest++;
    }
    /* Nothing below the name: a second '/' is not the grammar. */
    uint32_t name_len = 0u;
    for (const char *p = rest; *p != '\0'; p++) {
        if (*p == '/' || name_len == K_VFS_NAME_MAX) {
            return false;
        }
        name_len++;
    }
    if (name_len == 0u) {
        return false;
    }
    char prefix[K_VFS_NAME_MAX + 1u];
    memcpy(prefix, path + 1, prefix_len);
    prefix[prefix_len] = '\0';
    for (unsigned i = 0; i < K_MAX_MOUNTS; i++) {
        if (s_mounts[i].prefix != NULL && strcmp(s_mounts[i].prefix, prefix) == 0) {
            out->kind = K_VNODE_NONE;
            return s_mounts[i].lookup(rest, out);
        }
    }
    return false;
}

void k_vfs_mount_dev(void)
{
    k_vfs_mount("dev", dev_lookup);
}
