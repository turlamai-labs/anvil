/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * Path resolution. A path is first made absolute and clean
 * (k_vfs_normalize): a relative path is put under the process's working
 * directory, "." is dropped and ".." takes one component off. Then the
 * mount table, a short array searched in order, decides by the first
 * component which file system owns the path; the rest of the path,
 * below the mount point, belongs to that file system, which walks it
 * and answers with a vnode. The device table is a file system too (the
 * one behind /dev): its root is the table, and it has no directories.
 *
 * The mount table is keyed on the first component only, so nothing is
 * mounted inside a directory: which is why ".." can be resolved by
 * name, before any file system is asked, with the same answer a walk
 * would give. A symbolic link is the one entry whose name is not what
 * it is: k_vfs_lookup follows it (the last component of a path only),
 * so the file systems never see a link in the middle of a path.
 */

#include <lib/string.h>

#include <unix/kernel/k_errno.h>
#include <unix/kernel/k_vfs.h>

struct k_mount {
    const char *prefix;
    k_vfs_lookup_fn lookup;
    k_vfs_create_fn create;   /* NULL: read-only */
    k_vfs_mkdir_fn mkdir;    /* NULL: no directories of its own */
    k_vfs_remove_fn remove;  /* NULL: read-only */
    k_vfs_link_fn link;      /* NULL: no hard links */
    k_vfs_rename_fn rename;  /* NULL: read-only */
    k_vfs_symlink_fn symlink; /* NULL: no symbolic links */
};

static struct k_mount s_mounts[K_MAX_MOUNTS];
/* The prefix of a mount made at run time is a copy here (the caller's
 * buffer is not kept); the mounts made at boot point at their own text. */
static char s_prefixes[K_MAX_MOUNTS][K_VFS_NAME_MAX + 1u];

/* Every file system starts its vnodes here (see k_vfs.h). */
void k_vnode_init(k_vnode *out, const char *name)
{
    memset(out, 0, sizeof(*out));
    out->name = name;
}

static bool dev_readdir(const k_vnode *dir, uint32_t index, const char **name)
{
    (void)dir;
    /* The character devices first, then the block devices, with no gap:
     * a table's free slot is not an entry, so the index counts names. */
    uint32_t seen = 0u;
    for (unsigned i = 0u; i < K_MAX_DEVS + K_MAX_BLKS; i++) {
        const char *n = i < K_MAX_DEVS ? k_dev_name(i) : k_blk_name(i - K_MAX_DEVS);
        if (n == NULL) {
            continue;
        }
        if (seen++ == index) {
            *name = n;
            return true;
        }
    }
    return false;
}

static bool dev_lookup(const char *path, k_vnode *out)
{
    if (*path == '\0') {
        /* "/dev" itself: the tables, listed in registration order. */
        k_vnode_init(out, "dev");
        out->kind = K_VNODE_DIR;
        out->readdir = dev_readdir;
        return true;
    }
    /* One name, nothing below it: a device has no entries. */
    if (path[strcspn(path, "/")] != '\0') {
        return false;
    }
    const struct k_dev *dev = k_dev_find(path);
    if (dev != NULL) {
        k_vnode_init(out, dev->name);
        out->kind = K_VNODE_DEV;
        out->dev = dev;
        return true;
    }
    const struct k_blk *blk = k_blk_find(path);
    if (blk != NULL) {
        /* A block device as a file of its sectors: read and write at a
         * byte position, a whole sector at a time under it (k_blk.c). */
        k_vnode_init(out, blk->name);
        out->kind = K_VNODE_BLK;
        out->blk = blk;
        out->size = blk->sectors * K_BLK_SECTOR;
        out->read = k_blk_vnode_read;
        out->write = blk->write == NULL ? NULL : k_blk_vnode_write;
        return true;
    }
    return false;
}

bool k_vfs_mount(const char *prefix, k_vfs_lookup_fn lookup, k_vfs_create_fn create,
                k_vfs_mkdir_fn mkdir, k_vfs_remove_fn remove, k_vfs_link_fn link,
                k_vfs_rename_fn rename, k_vfs_symlink_fn symlink)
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
            s_mounts[i].create = create;
            s_mounts[i].mkdir = mkdir;
            s_mounts[i].remove = remove;
            s_mounts[i].link = link;
            s_mounts[i].rename = rename;
            s_mounts[i].symlink = symlink;
            return true;
        }
    }
    return false;
}

/* The grammar of a path: components of 1 to K_VFS_NAME_MAX characters
 * separated by one or more '/', each component "." or ".." or a name.
 * A path may start with '/' (absolute) or not (relative to the working
 * directory). "" is the working directory. */
static bool components_ok(const char *path)
{
    const char *p = path;
    while (*p == '/') {
        p++;
    }
    while (*p != '\0') {
        const char *start = p;
        while (*p != '\0' && *p != '/') {
            p++;
        }
        if ((uint32_t)(p - start) > K_VFS_NAME_MAX) {
            return false;
        }
        while (*p == '/') {
            p++;
        }
    }
    return true;
}

bool k_vfs_normalize(const char *path, const char *cwd, char out[K_VFS_PATH_MAX + 1u])
{
    if (path == NULL || !components_ok(path)) {
        return false;
    }
    char abs[K_VFS_PATH_MAX + 1u];
    if (path[0] == '/') {
        if (strlen(path) > K_VFS_PATH_MAX) {
            return false;
        }
        strcpy(abs, path);
    } else {
        const char *base = (cwd != NULL) ? cwd : "/";
        if (strlen(base) + 1u + strlen(path) > K_VFS_PATH_MAX) {
            return false;
        }
        strcpy(abs, base);
        if (abs[strlen(abs) - 1u] != '/') {
            strcat(abs, "/");
        }
        strcat(abs, path);
    }
    /* Clean: every component is appended to out; ".." takes the last one
     * off, "." and empty components are dropped, so the root's ".." is
     * the root. */
    uint32_t n = 0u;   /* the number of components in out */
    size_t len = 0u;
    out[0] = '\0';
    const char *p = abs;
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
        size_t clen = (size_t)(p - start);
        if (clen == 1u && start[0] == '.') {
            continue;
        }
        if (clen == 2u && start[0] == '.' && start[1] == '.') {
            if (n > 0u) {
                while (len > 0u && out[len - 1u] != '/') {
                    len--;
                }
                len--;   /* the '/' before it */
                out[len] = '\0';
                n--;
            }
            continue;
        }
        if (len + 1u + clen > K_VFS_PATH_MAX) {
            return false;
        }
        out[len++] = '/';
        memcpy(out + len, start, clen);
        len += clen;
        out[len] = '\0';
        n++;
    }
    if (len == 0u) {
        out[0] = '/';
        out[1] = '\0';
    }
    return true;
}

/* The mount that owns the path (the one lookup goes to), or NULL. The
 * split is shared by every operation. `rest` is the path below the
 * mount point, in the clean form k_vfs_normalize makes. */
static struct k_mount *mount_for(const char *path, const char **rest)
{
    if (path[0] != '/') {
        return NULL;
    }
    /* Split at the first '/': the mount point and the rest. */
    const char *p = path + 1;
    uint32_t prefix_len = 0u;
    while (p[prefix_len] != '\0' && p[prefix_len] != '/') {
        prefix_len++;
    }
    if (prefix_len == 0u || prefix_len > K_VFS_NAME_MAX) {
        return NULL;
    }
    const char *r = p + prefix_len;
    if (*r == '/') {
        r++;
    }
    char prefix[K_VFS_NAME_MAX + 1u];
    memcpy(prefix, p, prefix_len);
    prefix[prefix_len] = '\0';
    for (unsigned i = 0; i < K_MAX_MOUNTS; i++) {
        if (s_mounts[i].prefix != NULL && strcmp(s_mounts[i].prefix, prefix) == 0) {
            *rest = r;
            return &s_mounts[i];
        }
    }
    return NULL;
}

/* "/": the directory of mount points, in table order. It is the kernel's
 * own, not a file system's. */
static bool root_readdir(const k_vnode *dir, uint32_t index, const char **name)
{
    (void)dir;
    uint32_t i = 0u;
    for (unsigned m = 0; m < K_MAX_MOUNTS; m++) {
        if (s_mounts[m].prefix != NULL) {
            if (i == index) {
                *name = s_mounts[m].prefix;
                return true;
            }
            i++;
        }
    }
    return false;
}

static bool lookup_mount(struct k_mount *m, const char *rest, k_vnode *out)
{
    k_vnode_init(out, "");
    out->kind = K_VNODE_NONE;
    bool found = m->lookup(rest, out);
    /* After the file system made the vnode: it starts from k_vnode_init. */
    if (found) {
        out->mount = m->prefix;
    }
    return found;
}

static struct k_mount *mount_by_prefix(const char *prefix)
{
    for (unsigned i = 0; i < K_MAX_MOUNTS; i++) {
        if (s_mounts[i].prefix != NULL && strcmp(s_mounts[i].prefix, prefix) == 0) {
            return &s_mounts[i];
        }
    }
    return NULL;
}

static bool one_component(const char *name)
{
    if (*name == '\0' || strlen(name) > K_VFS_NAME_MAX) {
        return false;
    }
    for (const char *p = name; *p != '\0'; p++) {
        if (*p == '/') {
            return false;
        }
    }
    return true;
}

int k_vfs_bind(const char *source, const char *target)
{
    if (!one_component(source) || !one_component(target)) {
        return -EINVAL;
    }
    struct k_mount *src = mount_by_prefix(source);
    if (src == NULL) {
        return -ENOENT;
    }
    if (mount_by_prefix(target) != NULL) {
        return -EBUSY;
    }
    for (unsigned i = 0; i < K_MAX_MOUNTS; i++) {
        if (s_mounts[i].prefix == NULL) {
            s_mounts[i] = *src;
            strcpy(s_prefixes[i], target);
            s_mounts[i].prefix = s_prefixes[i];
            return 0;
        }
    }
    return -ENFILE;
}

int k_vfs_umount(const char *target)
{
    struct k_mount *m = one_component(target) ? mount_by_prefix(target) : NULL;
    if (m == NULL) {
        return -ENOENT;
    }
    unsigned i = (unsigned)(m - s_mounts);
    memset(m, 0, sizeof(*m));
    s_prefixes[i][0] = '\0';
    return 0;
}

bool k_vfs_mount_point(const char *path, const char *cwd, char *name)
{
    char abs[K_VFS_PATH_MAX + 1u];
    if (!k_vfs_normalize(path, cwd, abs) || abs[0] != '/' || abs[1] == '\0' ||
        !one_component(abs + 1)) {
        return false;
    }
    strcpy(name, abs + 1);
    return true;
}

/* One step of a lookup: the entry the path names, a link answered as
 * the link. */
static bool lookup_entry(const char *path, const char *cwd, k_vnode *out)
{
    char abs[K_VFS_PATH_MAX + 1u];
    const char *rest;
    struct k_mount *m = k_vfs_normalize(path, cwd, abs) ? mount_for(abs, &rest) : NULL;
    if (m == NULL) {
        if (k_vfs_normalize(path, cwd, abs) && abs[0] == '/' && abs[1] == '\0') {
            k_vnode_init(out, "/");
            out->kind = K_VNODE_DIR;
            out->readdir = root_readdir;
            return true;
        }
        return false;
    }
    return lookup_mount(m, rest, out);
}

/* Reads the target of a link vnode into target (terminated). */
static bool link_target(const k_vnode *link, char target[K_VFS_PATH_MAX + 1u])
{
    uint32_t len = link->size;
    if (link->read == NULL) {
        return false;
    }
    if (len > K_VFS_PATH_MAX) {
        len = K_VFS_PATH_MAX;
    }
    if (link->read(link, 0u, (uint8_t *)target, len) != (int)len) {
        return false;
    }
    target[len] = '\0';
    return len != 0u;
}

bool k_vfs_lookup_link(const char *path, const char *cwd, k_vnode *out)
{
    return lookup_entry(path, cwd, out);
}

bool k_vfs_lookup(const char *path, const char *cwd, k_vnode *out)
{
    char at[K_VFS_PATH_MAX + 1u];
    if (strlen(path) > K_VFS_PATH_MAX) {
        return false;
    }
    strcpy(at, path);
    for (unsigned depth = 0u;; depth++) {
        if (!lookup_entry(at, cwd, out)) {
            return false;
        }
        if (out->kind != K_VNODE_LINK) {
            return true;
        }
        if (depth == K_VFS_LINK_DEPTH) {
            k_errno_set(ELOOP);
            return false;
        }
        char target[K_VFS_PATH_MAX + 1u];
        if (!link_target(out, target)) {
            return false;
        }
        if (target[0] == '/') {
            strcpy(at, target);
            continue;
        }
        /* Relative to the link's directory: the path so far, absolute,
         * without its last component. */
        char abs[K_VFS_PATH_MAX + 1u];
        if (!k_vfs_normalize(at, cwd, abs)) {
            return false;
        }
        unsigned cut = 0u;
        for (unsigned i = 0u; abs[i] != '\0'; i++) {
            if (abs[i] == '/') {
                cut = i + 1u;
            }
        }
        /* abs is absolute: cut is past the first '/', so the directory
         * is abs[0 .. cut) and "/" when the link is in the root. */
        unsigned i = cut;
        for (unsigned j = 0u; target[j] != '\0'; j++) {
            if (i >= K_VFS_PATH_MAX) {
                return false;
            }
            abs[i++] = target[j];
        }
        abs[i] = '\0';
        strcpy(at, abs);
    }
}

bool k_vfs_symlink(const char *target, const char *path, const char *cwd)
{
    char abs[K_VFS_PATH_MAX + 1u];
    const char *rest;
    struct k_mount *m = k_vfs_normalize(path, cwd, abs) ? mount_for(abs, &rest) : NULL;
    if (m == NULL || m->symlink == NULL || *rest == '\0' || strlen(target) == 0u) {
        return false;
    }
    return m->symlink(target, rest);
}

int k_vfs_readlink(const char *path, const char *cwd, char *buf, uint32_t n)
{
    k_vnode link;
    if (!lookup_entry(path, cwd, &link) || link.kind != K_VNODE_LINK) {
        return -1;
    }
    char target[K_VFS_PATH_MAX + 1u];
    if (!link_target(&link, target)) {
        return -1;
    }
    uint32_t len = (uint32_t)strlen(target);
    uint32_t take = len < n ? len : n;
    memcpy(buf, target, take);
    return (int)take;
}

bool k_vfs_create(const char *path, const char *cwd, k_vnode *out)
{
    char abs[K_VFS_PATH_MAX + 1u];
    const char *rest;
    struct k_mount *m = k_vfs_normalize(path, cwd, abs) ? mount_for(abs, &rest) : NULL;
    if (m == NULL || m->create == NULL) {
        return false;
    }
    k_vnode_init(out, "");
    out->kind = K_VNODE_NONE;
    return m->create(rest, out);
}

bool k_vfs_mkdir(const char *path, const char *cwd)
{
    char abs[K_VFS_PATH_MAX + 1u];
    const char *rest;
    struct k_mount *m = k_vfs_normalize(path, cwd, abs) ? mount_for(abs, &rest) : NULL;
    if (m == NULL || m->mkdir == NULL || *rest == '\0') {
        return false;
    }
    return m->mkdir(rest);
}

bool k_vfs_remove(const char *path, const char *cwd, bool directory)
{
    char abs[K_VFS_PATH_MAX + 1u];
    const char *rest;
    struct k_mount *m = k_vfs_normalize(path, cwd, abs) ? mount_for(abs, &rest) : NULL;
    if (m == NULL || m->remove == NULL || *rest == '\0') {
        return false;
    }
    return m->remove(rest, directory);
}

bool k_vfs_link(const char *existing, const char *path, const char *cwd)
{
    char abs[K_VFS_PATH_MAX + 1u];
    char abs2[K_VFS_PATH_MAX + 1u];
    const char *from;
    const char *to;
    struct k_mount *m = k_vfs_normalize(existing, cwd, abs) ? mount_for(abs, &from) : NULL;
    struct k_mount *m2 = k_vfs_normalize(path, cwd, abs2) ? mount_for(abs2, &to) : NULL;
    /* Two names of one file are in one file system: a link across two
     * would be a copy, which link is not. */
    if (m == NULL || m != m2 || m->link == NULL || *from == '\0' || *to == '\0') {
        return false;
    }
    return m->link(from, to);
}

bool k_vfs_rename(const char *from, const char *to, const char *cwd)
{
    char abs[K_VFS_PATH_MAX + 1u];
    char abs2[K_VFS_PATH_MAX + 1u];
    const char *rest;
    const char *rest2;
    struct k_mount *m = k_vfs_normalize(from, cwd, abs) ? mount_for(abs, &rest) : NULL;
    struct k_mount *m2 = k_vfs_normalize(to, cwd, abs2) ? mount_for(abs2, &rest2) : NULL;
    if (m == NULL || m != m2 || m->rename == NULL || *rest == '\0' || *rest2 == '\0') {
        return false;
    }
    return m->rename(rest, rest2);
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
    k_vfs_mount("dev", dev_lookup, NULL, NULL, NULL, NULL, NULL, NULL);
}
