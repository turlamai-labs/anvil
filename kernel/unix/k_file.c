/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * The two tables. A description counts its descriptors (refs); the last
 * close frees it. The per-process table is a two-dimensional array of
 * pointers: the process ids are small and static, like everything else
 * in the kernel, and a real descriptor table would be one of the things
 * a process owns and frees on exit. The vnode is held by value: what a
 * file is does not change while it is open.
 */

#include <lib/string.h>

#include <kernel/unix/k_file.h>

struct k_file {
    k_vnode vnode;
    bool used;
    uint32_t pos;   /* files only: where the next read starts */
    uint32_t refs; /* descriptors referring to this description */
};

static struct k_file s_open[K_OPEN_MAX];
static struct k_file *s_fds[K_MAX_PROCS][K_MAX_FDS];

static bool pid_ok(k_pid pid)
{
    return pid > K_PID_NONE && pid < K_MAX_PROCS;
}

static struct k_file *desc_get(k_pid pid, int fd)
{
    if (!pid_ok(pid) || fd < 0 || (uint32_t)fd >= K_MAX_FDS) {
        return NULL;
    }
    return s_fds[pid][fd];
}

static void desc_put(struct k_file *f)
{
    f->refs--;
    if (f->refs == 0u) {
        f->used = false;
    }
}

int k_file_open(k_pid pid, const char *path)
{
    k_vnode vnode;
    if (!pid_ok(pid) || !k_vfs_lookup(path, &vnode)) {
        return K_FD_NONE;
    }
    int fd = K_FD_NONE;
    for (int i = 0; (uint32_t)i < K_MAX_FDS; i++) {
        if (s_fds[pid][i] == NULL) {
            fd = i;
            break;
        }
    }
    struct k_file *f = NULL;
    for (unsigned i = 0; fd != K_FD_NONE && i < K_OPEN_MAX; i++) {
        if (!s_open[i].used) {
            f = &s_open[i];
            break;
        }
    }
    if (f == NULL) {
        return K_FD_NONE;
    }
    f->vnode = vnode;
    f->used = true;
    f->pos = 0u;
    f->refs = 1u;
    s_fds[pid][fd] = f;
    return fd;
}

int k_file_read(k_pid pid, int fd, uint8_t *buf, uint32_t n)
{
    struct k_file *f = desc_get(pid, fd);
    if (f == NULL) {
        return -1;
    }
    if (f->vnode.kind == K_VNODE_DEV) {
        return (int)f->vnode.dev->read(buf, n);
    }
    if (f->vnode.kind == K_VNODE_FILE) {
        uint32_t left = f->vnode.size - f->pos;
        uint32_t take = n < left ? n : left;
        memcpy(buf, f->vnode.data + f->pos, take);
        f->pos += take;
        return (int)take;
    }
    if (f->vnode.kind == K_VNODE_DIR) {
        /* One read, one entry: the next name, NUL-terminated; 0 at the
         * end of the directory. The position is the entry's index. */
        const char *name;
        if (!k_vfs_readdir(&f->vnode, f->pos, &name)) {
            return 0;
        }
        uint32_t len = (uint32_t)strlen(name) + 1u;
        if (n < len) {
            return -1;
        }
        memcpy(buf, name, len);
        f->pos++;
        return (int)len;
    }
    return -1;
}

int k_file_write(k_pid pid, int fd, const uint8_t *buf, uint32_t n)
{
    struct k_file *f = desc_get(pid, fd);
    if (f == NULL || f->vnode.kind != K_VNODE_DEV || f->vnode.dev->write == NULL) {
        return -1;
    }
    return (int)f->vnode.dev->write(buf, n);
}

int k_file_close(k_pid pid, int fd)
{
    struct k_file *f = desc_get(pid, fd);
    if (f == NULL) {
        return -1;
    }
    s_fds[pid][fd] = NULL;
    desc_put(f);
    return 0;
}

void k_file_fork(k_pid parent, k_pid child)
{
    if (!pid_ok(parent) || !pid_ok(child)) {
        return;
    }
    for (unsigned fd = 0; fd < K_MAX_FDS; fd++) {
        s_fds[child][fd] = s_fds[parent][fd];
        if (s_fds[child][fd] != NULL) {
            s_fds[child][fd]->refs++;
        }
    }
}

void k_file_exit(k_pid pid)
{
    if (!pid_ok(pid)) {
        return;
    }
    for (unsigned fd = 0; fd < K_MAX_FDS; fd++) {
        if (s_fds[pid][fd] != NULL) {
            desc_put(s_fds[pid][fd]);
            s_fds[pid][fd] = NULL;
        }
    }
}
