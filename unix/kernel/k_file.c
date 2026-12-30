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

#include <unix/kernel/k_cache.h>
#include <unix/kernel/k_errno.h>
#include <unix/kernel/k_file.h>
#include <unix/kernel/k_proc.h>

struct k_file {
    k_vnode vnode;
    bool used;
    uint32_t pos;   /* files only: where the next read starts */
    uint32_t refs; /* descriptors referring to this description */
    uint32_t flags; /* K_OPEN_*: what the descriptors may do with it */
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

static int fd_free(k_pid pid)
{
    for (int i = 0; (uint32_t)i < K_MAX_FDS; i++) {
        if (s_fds[pid][i] == NULL) {
            return i;
        }
    }
    return K_FD_NONE;
}

static void desc_put(struct k_file *f)
{
    f->refs--;
    if (f->refs == 0u) {
        /* The last descriptor of the description is gone: a vnode that
         * counts its open ends (a pipe) is told. */
        if (f->vnode.closed != NULL) {
            f->vnode.closed(&f->vnode);
        }
        f->used = false;
    }
}

int k_file_open_vnode(k_pid pid, const k_vnode *vnode, uint32_t flags)
{
    if (!pid_ok(pid)) {
        k_errno_set(EBADF);
        return K_FD_NONE;
    }
    int fd = fd_free(pid);
    struct k_file *f = NULL;
    for (unsigned i = 0; fd != K_FD_NONE && i < K_OPEN_MAX; i++) {
        if (!s_open[i].used) {
            f = &s_open[i];
            break;
        }
    }
    if (fd == K_FD_NONE) {
        k_errno_set(EMFILE);   /* this process has every descriptor */
        return K_FD_NONE;
    }
    if (f == NULL) {
        k_errno_set(ENFILE);   /* the kernel's table of descriptions is full */
        return K_FD_NONE;
    }
    f->vnode = *vnode;
    f->used = true;
    f->pos = 0u;
    /* Appending: the position starts at the end (and every write below
     * puts it there again, so a lseek does not move an appending write). */
    if ((flags & K_OPEN_APPEND) != 0u) {
        f->pos = vnode->size_fn != NULL ? vnode->size_fn(vnode) : vnode->size;
    }
    f->refs = 1u;
    f->flags = flags;
    s_fds[pid][fd] = f;
    if (f->vnode.opened != NULL) {
        f->vnode.opened(&f->vnode);
    }
    return fd;
}

int k_file_open(k_pid pid, const char *path, uint32_t flags)
{
    k_vnode vnode;
    if (!pid_ok(pid)) {
        k_errno_set(EBADF);
        return K_FD_NONE;
    }
    const char *cwd = k_proc_cwd(pid);
    if (!k_vfs_lookup(path, cwd, &vnode)) {
        if (k_errno != 0) {
            return K_FD_NONE;   /* ELOOP: the kernel said why */
        }
        if ((flags & K_OPEN_CREAT) == 0u) {
            k_errno_set(ENOENT);
            return K_FD_NONE;
        }
        if (!k_vfs_create(path, cwd, &vnode)) {
            k_errno_set(ENOSPC);   /* no node or no block left for a new file */
            return K_FD_NONE;
        }
    }
    if ((flags & K_OPEN_TRUNC) != 0u && vnode.truncate != NULL) {
        (void)vnode.truncate(&vnode, 0u);
        /* The file's old pages are not the new file's: out of the cache. */
        k_cache_drop(&vnode);
        flags &= ~K_OPEN_TRUNC;   /* a flag of the open, not of the description */
    }
    return k_file_open_vnode(pid, &vnode, flags);
}

int k_file_mkdir(const char *path, const char *cwd)
{
    if (k_vfs_mkdir(path, cwd)) {
        return 0;
    }
    k_vnode v;
    k_errno_set(k_vfs_lookup(path, cwd, &v) ? EEXIST : ENOENT);
    return -1;
}

int k_file_stat(const char *path, const char *cwd, uint32_t *kind, uint32_t *size)
{
    k_vnode vnode;
    if (!k_vfs_lookup(path, cwd, &vnode)) {
        if (k_errno == 0) {
            k_errno_set(ENOENT);
        }
        return -1;
    }
    *kind = (uint32_t)vnode.kind;
    *size = vnode.kind == K_VNODE_FILE || vnode.kind == K_VNODE_BLK ? vnode.size : 0u;
    return 0;
}

int k_file_chdir(const char *path, const char *cwd, char out[K_VFS_PATH_MAX + 1u])
{
    if (!k_vfs_normalize(path, cwd, out)) {
        k_errno_set(EINVAL);
        return -1;
    }
    k_vnode dir;
    if (!k_vfs_lookup(out, "/", &dir) || dir.kind != K_VNODE_DIR) {
        k_errno_set(k_vfs_lookup(out, "/", &dir) ? ENOTDIR : ENOENT);
        return -1;
    }
    return 0;
}

/* Whether a descriptor of any process holds the file of vnode `v`: the
 * description holds its vnode by value, so the file system's own handle
 * (fs_data) is what identifies the file. */
static bool file_is_open(const k_vnode *v)
{
    for (unsigned i = 0; i < K_OPEN_MAX; i++) {
        if (s_open[i].used && s_open[i].vnode.kind == K_VNODE_FILE &&
            s_open[i].vnode.fs_data == v->fs_data && s_open[i].vnode.read == v->read) {
            return true;
        }
    }
    return false;
}

int k_file_unlink(const char *path, const char *cwd, bool directory)
{
    /* The entry itself: a symbolic link is removed, not what it names. */
    k_vnode v;
    if (!k_vfs_lookup_link(path, cwd, &v)) {
        k_errno_set(ENOENT);
        return -1;
    }
    if ((v.kind == K_VNODE_DIR) != directory) {
        k_errno_set(directory ? ENOTDIR : EISDIR);
        return -1;
    }
    if (!directory && file_is_open(&v)) {
        k_errno_set(EBUSY);   /* an open file keeps its inode number */
        return -1;
    }
    /* The inode number may be given to the next file made: its pages
     * are not that file's. */
    k_cache_drop(&v);
    if (!k_vfs_remove(path, cwd, directory)) {
        k_errno_set(directory ? ENOTEMPTY : EIO);
        return -1;
    }
    return 0;
}

int k_file_rename(const char *from, const char *to, const char *cwd)
{
    k_vnode v;
    if (k_vfs_lookup(to, cwd, &v) && v.kind == K_VNODE_FILE) {
        if (file_is_open(&v)) {
            k_errno_set(EBUSY);
            return -1;
        }
        k_cache_drop(&v);   /* what the new name names goes: its pages with it */
    }
    if (!k_vfs_rename(from, to, cwd)) {
        k_vnode from_v;
        k_errno_set(k_vfs_lookup(from, cwd, &from_v) ? EINVAL : ENOENT);
        return -1;
    }
    return 0;
}

int k_file_link(const char *existing, const char *path, const char *cwd)
{
    if (!k_vfs_link(existing, path, cwd)) {
        k_vnode v;
        k_errno_set(k_vfs_lookup(existing, cwd, &v) ? EEXIST : ENOENT);
        return -1;
    }
    return 0;
}

int k_file_symlink(const char *target, const char *path, const char *cwd)
{
    k_vnode v;
    if (k_vfs_lookup_link(path, cwd, &v)) {
        k_errno_set(EEXIST);
        return -1;
    }
    /* ENOENT: the directory is not there, or the file system mounted
     * there has no symbolic links (the RAM file system and the image). */
    if (!k_vfs_symlink(target, path, cwd)) {
        k_errno_set(ENOENT);
        return -1;
    }
    return 0;
}

int k_file_readlink(const char *path, const char *cwd, char *buf, uint32_t n)
{
    int len = k_vfs_readlink(path, cwd, buf, n);
    if (len >= 0) {
        return len;
    }
    k_vnode v;
    k_errno_set(k_vfs_lookup_link(path, cwd, &v) ? EINVAL : ENOENT);
    return -1;
}

int k_file_stat_link(const char *path, const char *cwd, uint32_t *kind, uint32_t *size)
{
    k_vnode vnode;
    if (!k_vfs_lookup_link(path, cwd, &vnode)) {
        k_errno_set(ENOENT);
        return -1;
    }
    *kind = (uint32_t)vnode.kind;
    *size = vnode.kind == K_VNODE_FILE || vnode.kind == K_VNODE_BLK ? vnode.size : 0u;
    return 0;
}

/* mount: the file system at `source` is mounted at `target` too
 * (k_vfs_bind); both are mount points, "/" and one name. umount: the
 * file system at `target` is taken away (k_vfs_umount), unless a
 * descriptor is open on something it answered: that file would go on
 * working under a name that no longer resolves, so -1 with EBUSY. A
 * page mapped from a file of the file system stays mapped. Each says
 * why in k_errno (k_errno.h). */
int k_file_mount(const char *source, const char *target, const char *cwd)
{
    char src[K_VFS_NAME_MAX + 1u];
    char dst[K_VFS_NAME_MAX + 1u];
    if (!k_vfs_mount_point(source, cwd, src) || !k_vfs_mount_point(target, cwd, dst)) {
        k_errno_set(EINVAL);
        return -1;
    }
    int rc = k_vfs_bind(src, dst);
    if (rc != 0) {
        k_errno_set((uint32_t)-rc);
        return -1;
    }
    return 0;
}

int k_file_umount(const char *target, const char *cwd)
{
    char dst[K_VFS_NAME_MAX + 1u];
    if (!k_vfs_mount_point(target, cwd, dst)) {
        k_errno_set(EINVAL);
        return -1;
    }
    for (unsigned i = 0; i < K_OPEN_MAX; i++) {
        if (s_open[i].used && s_open[i].vnode.mount != NULL &&
            strcmp(s_open[i].vnode.mount, dst) == 0) {
            k_errno_set(EBUSY);
            return -1;
        }
    }
    int rc = k_vfs_umount(dst);
    if (rc != 0) {
        k_errno_set((uint32_t)-rc);
        return -1;
    }
    return 0;
}

bool k_file_vnode(k_pid pid, int fd, k_vnode *out)
{
    struct k_file *f = desc_get(pid, fd);
    if (f == NULL) {
        return false;
    }
    *out = f->vnode;
    return true;
}

int k_file_dup(k_pid pid, int fd)
{
    struct k_file *f = desc_get(pid, fd);
    if (f == NULL) {
        k_errno_set(EBADF);
        return K_FD_NONE;
    }
    int copy = fd_free(pid);
    if (copy == K_FD_NONE) {
        k_errno_set(EMFILE);
        return K_FD_NONE;
    }
    f->refs++;
    s_fds[pid][copy] = f;
    return copy;
}

int k_file_dup2(k_pid pid, int oldfd, int newfd)
{
    struct k_file *f = desc_get(pid, oldfd);
    if (f == NULL || !pid_ok(pid) || newfd < 0 || (uint32_t)newfd >= K_MAX_FDS) {
        k_errno_set(EBADF);
        return K_FD_NONE;
    }
    if (newfd == oldfd) {
        return newfd;
    }
    if (s_fds[pid][newfd] != NULL) {
        desc_put(s_fds[pid][newfd]);
    }
    f->refs++;
    s_fds[pid][newfd] = f;
    return newfd;
}

/* Whether a read (write) on the description would be answered now, from
 * the vnode (k_vfs.h); a vnode with no answer to give is always ready. */
static int desc_ready(const struct k_file *f, bool write)
{
    if (f->vnode.ready == NULL) {
        return 1;
    }
    return f->vnode.ready(&f->vnode, f->pos, write);
}

int k_file_select(k_pid pid, uint32_t nfds, uint32_t *readfds, uint32_t *writefds, uint32_t timeout_ticks)
{
    if (!pid_ok(pid)) {
        k_errno_set(EBADF);
        return -1;
    }
    /* A call made again after its time ran out answers 0 once nothing is
     * ready now (k_proc_block_until, k_proc_timed_out). */
    bool timed_out = k_proc_timed_out();
    uint32_t wanted_r = *readfds, wanted_w = *writefds;
    for (;;) {
        uint32_t ready_r = 0u, ready_w = 0u;
        uint32_t count = 0u;
        bool can_wait = false;
        for (uint32_t fd = 0; fd < nfds && fd < K_FD_SET_MAX; fd++) {
            uint32_t bit = 1u << fd;
            struct k_file *f = desc_get(pid, (int)fd);
            if (((wanted_r | wanted_w) & bit) != 0u && f == NULL) {
                k_errno_set(EBADF);
                return -1;
            }
            if (f == NULL) {
                continue;
            }
            if ((wanted_r & bit) != 0u) {
                int r = desc_ready(f, false);
                if (r > 0) {
                    ready_r |= bit;
                    count++;
                } else if (f->vnode.wait != NULL) {
                    can_wait = true;
                }
            }
            if ((wanted_w & bit) != 0u) {
                int r = desc_ready(f, true);
                if (r > 0) {
                    ready_w |= bit;
                    count++;
                } else if (f->vnode.wait != NULL) {
                    can_wait = true;
                }
            }
        }
        /* Something is ready, or nothing asked about can ever become
         * ready (so waiting would be forever): answer now. */
        if (count != 0u || !can_wait) {
            *readfds = ready_r;
            *writefds = ready_w;
            return (int)count;
        }
        /* Nothing yet: wait on every vnode asked about that is not
         * ready, then block; the first of them to be ready wakes the
         * process (the others' bits stay until their side is woken,
         * which can only mean a call made again that blocks again). */
        if (timed_out) {
            /* The call was made again after its time ran out (k_proc_block_until):
             * nothing became ready in time. */
            *readfds = 0u;
            *writefds = 0u;
            return 0;
        }
        for (uint32_t fd = 0; fd < nfds && fd < K_FD_SET_MAX; fd++) {
            uint32_t bit = 1u << fd;
            struct k_file *f = desc_get(pid, (int)fd);
            if (f == NULL) {
                continue;
            }
            if ((wanted_r & bit & ~ready_r) != 0u && desc_ready(f, false) == 0 && f->vnode.wait != NULL) {
                f->vnode.wait(&f->vnode, false);
            }
            if ((wanted_w & bit & ~ready_w) != 0u && desc_ready(f, true) == 0 && f->vnode.wait != NULL) {
                f->vnode.wait(&f->vnode, true);
            }
        }
        if (timeout_ticks == 0u) {
            k_proc_block();
        } else {
            k_proc_block_until(k_proc_ticks() + timeout_ticks);
        }
    }
}

int k_file_read(k_pid pid, int fd, uint8_t *buf, uint32_t n)
{
    struct k_file *f = desc_get(pid, fd);
    if (f == NULL) {
        k_errno_set(EBADF);
        return -1;
    }
    if ((f->flags & K_OPEN_WRONLY) == K_OPEN_WRONLY) {
        k_errno_set(EBADF);   /* open for writing only */
        return -1;
    }
    if (f->vnode.kind == K_VNODE_DEV) {
        return (int)f->vnode.dev->read(buf, n);
    }
    /* A file or a block device: through the vnode's read function. A file
     * ends at its size; a stream (a pipe) ends when its read function
     * says so, and has no position to keep. */
    if ((f->vnode.kind == K_VNODE_FILE || f->vnode.kind == K_VNODE_BLK) && f->vnode.read != NULL) {
        if (!f->vnode.stream && f->pos > f->vnode.size) {
            return 0;
        }
        /* A file read through the page cache (k_cache.h) when it can be;
         * a block device, or a file out of room in the cache, through the
         * vnode. */
        int got = k_cacheable(&f->vnode) ? k_cache_read(&f->vnode, f->pos, buf, n)
                                        : f->vnode.read(&f->vnode, f->pos, buf, n);
        if (got == K_VFS_WOULD_BLOCK) {
            /* Nothing now, later maybe (a pipe): the process waits on the
             * vnode, and the call is made again from its start when it is
             * woken, so the position is not moved here. */
            if (f->vnode.wait == NULL) {
                k_errno_set(EAGAIN);
                return -1;
            }
            f->vnode.wait(&f->vnode, false);
            k_proc_block();
        }
        if (got > 0 && !f->vnode.stream) {
            f->pos += (uint32_t)got;
        }
        return got;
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
            k_errno_set(EINVAL);
            return -1;
        }
        memcpy(buf, name, len);
        f->pos++;
        return (int)len;
    }
    k_errno_set(EINVAL);
    return -1;
}

int k_file_write(k_pid pid, int fd, const uint8_t *buf, uint32_t n)
{
    struct k_file *f = desc_get(pid, fd);
    if (f == NULL) {
        k_errno_set(EBADF);
        return -1;
    }
    if ((f->flags & (K_OPEN_WRONLY | K_OPEN_RDWR)) == 0u) {
        k_errno_set(EBADF);   /* open for reading only */
        return -1;
    }
    if (f->vnode.kind == K_VNODE_DEV) {
        return f->vnode.dev->write == NULL ? -1 : (int)f->vnode.dev->write(buf, n);
    }
    /* A file or a block device: through the file system, which says how
     * much it took. The position moves with it; a read-only file system
     * has no write. */
    if (f->vnode.kind != K_VNODE_FILE && f->vnode.kind != K_VNODE_BLK) {
        k_errno_set(EINVAL);
        return -1;
    }
    if (f->vnode.write == NULL) {
        k_errno_set(EROFS);
        return -1;
    }
    if ((f->flags & K_OPEN_APPEND) != 0u) {
        /* The end as the file system holds it now: a longer file since
         * this description was made is written after, not over. */
        f->pos = f->vnode.size_fn != NULL ? f->vnode.size_fn(&f->vnode) : f->vnode.size;
    }
    int wrote = k_cacheable(&f->vnode) ? k_cache_write(&f->vnode, f->pos, buf, n)
                                       : f->vnode.write(&f->vnode, f->pos, buf, n);
    if (wrote == K_VFS_WOULD_BLOCK) {
        if (f->vnode.wait == NULL) {
            k_errno_set(EAGAIN);
            return -1;
        }
        f->vnode.wait(&f->vnode, true);
        k_proc_block();
    }
    if (wrote > 0 && !f->vnode.stream) {
        f->pos += (uint32_t)wrote;   /* a file: the next write goes after this one */
    }
    return wrote;
}

int k_file_lseek(k_pid pid, int fd, int32_t offset, uint32_t whence, uint32_t *pos)
{
    struct k_file *f = desc_get(pid, fd);
    if (f == NULL) {
        k_errno_set(EBADF);
        return -1;
    }
    if (f->vnode.stream) {
        k_errno_set(ESPIPE);
        return -1;
    }
    if (f->vnode.kind == K_VNODE_DEV || f->vnode.kind == K_VNODE_DIR) {
        k_errno_set(EINVAL);
        return -1;   /* a thing with no position: a device, a directory */
    }
    /* The position is an unsigned byte count; a negative sum is before
     * the start and a positive one past the end is allowed, as in POSIX:
     * the next read finds the end, the next write makes a hole. */
    int64_t next;
    switch (whence) {
    case K_SEEK_SET:
        next = offset;
        break;
    case K_SEEK_CUR:
        next = (int64_t)(uint32_t)offset + (int64_t)f->pos;
        break;
    case K_SEEK_END:
        next = (int64_t)(uint32_t)offset + (int64_t)f->vnode.size;
        break;
    default:
        k_errno_set(EINVAL);
        return -1;
    }
    if (next < 0) {
        k_errno_set(EINVAL);   /* before the start of the file */
        return -1;
    }
    f->pos = (uint32_t)next;
    *pos = f->pos;
    return 0;
}

/* Makes the file of the description `size` bytes long (ftruncate): the
 * bytes past it are gone and the blocks they were in are free again. The
 * description must be open for writing. Every other open description of
 * the file learns the new size (each holds a copy of the vnode), and the
 * file's pages leave the cache: the ones past the end are not read
 * again, the ones under it are read in again when needed. */
int k_file_truncate(k_pid pid, int fd, uint32_t size)
{
    struct k_file *f = desc_get(pid, fd);
    if (f == NULL) {
        k_errno_set(EBADF);
        return -1;
    }
    if ((f->flags & (K_OPEN_WRONLY | K_OPEN_RDWR)) == 0u) {
        k_errno_set(EINVAL);   /* open for reading only */
        return -1;
    }
    if (f->vnode.kind != K_VNODE_FILE || f->vnode.truncate == NULL) {
        k_errno_set(EROFS);
        return -1;
    }
    if (f->vnode.truncate(&f->vnode, size) != 0) {
        k_errno_set(EIO);
        return -1;
    }
    k_cache_drop(&f->vnode);
    for (unsigned i = 0; i < K_OPEN_MAX; i++) {
        if (s_open[i].used && s_open[i].vnode.kind == K_VNODE_FILE &&
            s_open[i].vnode.fs_data == f->vnode.fs_data && s_open[i].vnode.read == f->vnode.read) {
            s_open[i].vnode.size = size;
        }
    }
    return 0;
}

/* Makes the file at `path` `size` bytes long (truncate), as above. */
int k_file_truncate_path(const char *path, const char *cwd, uint32_t size)
{
    k_vnode v;
    if (!k_vfs_lookup(path, cwd, &v)) {
        k_errno_set(ENOENT);
        return -1;
    }
    if (v.kind != K_VNODE_FILE || v.truncate == NULL) {
        k_errno_set(v.kind == K_VNODE_FILE ? EROFS : EINVAL);
        return -1;
    }
    if (v.truncate(&v, size) != 0) {
        k_errno_set(EIO);
        return -1;
    }
    k_cache_drop(&v);
    for (unsigned i = 0; i < K_OPEN_MAX; i++) {
        if (s_open[i].used && s_open[i].vnode.kind == K_VNODE_FILE &&
            s_open[i].vnode.fs_data == v.fs_data && s_open[i].vnode.read == v.read) {
            s_open[i].vnode.size = size;
        }
    }
    return 0;
}

/* fsync: every write of the file went to the disk before the write
 * answered (the cache is written through, k_cache.h), so there is
 * nothing to push; the call says the descriptor is open, and nothing
 * more. */
int k_file_sync(k_pid pid, int fd)
{
    struct k_file *f = desc_get(pid, fd);
    if (f == NULL) {
        k_errno_set(EBADF);
        return -1;
    }
    if (f->vnode.kind != K_VNODE_FILE && f->vnode.kind != K_VNODE_BLK) {
        k_errno_set(EINVAL);   /* a pipe or a device has nothing to push */
        return -1;
    }
    return 0;
}

int k_file_close(k_pid pid, int fd)
{
    struct k_file *f = desc_get(pid, fd);
    if (f == NULL) {
        k_errno_set(EBADF);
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
