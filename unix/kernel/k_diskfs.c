/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * The Bellows disk file system on a block device; the format is in
 * k_diskfs.h. It is mounted at "/disk" (k_diskfs_mount) and answers the
 * virtual file system (k_vfs.h) with vnodes: a directory lists the
 * entries in its blocks, a file reads and writes its blocks through the
 * block device. A vnode's fs_data is the number of its inode.
 *
 * Three buffers are all the file system keeps in memory: the block
 * bitmap (s_bitmap, written back whenever a block is taken or given up),
 * one block in flight (s_buf) and the indirect block of the file being
 * read or written (s_ind). Every inode is read from the disk when it is
 * needed and written back when it changes, so an inode is never more
 * than one block write out of date: this is the "no cache" simplification
 * the header names, and the reason every operation runs with interrupts
 * off (hal_critical_enter): two processes interleaving a read-modify-write
 * of the same block would lose one of their writes. The block device is
 * polled (k_virtio_blk.c), so the disk does not need interrupts either.
 */

#include <lib/string.h>

#include <hal/hal.h>

#include <unix/kernel/k_diskfs.h>
#include <unix/kernel/k_vfs.h>

/* Where the superblock's numbers are, in bytes from the start of block 0. */
#define SB_MAGIC 0u
#define SB_VERSION 12u
#define SB_BLOCKS 16u
#define SB_INODES 20u
#define SB_FIRST 24u
#define SB_ROOT 28u
#define SB_BITMAP 32u
#define SB_ITABLE 36u
#define SB_TBLOCKS 40u

/* An inode as it lies on the disk: 32 bytes, the fields in the header's
 * order, which is the order the compiler lays this struct out too (two
 * uint16, one uint32, six uint32: no padding). The CPU is little-endian
 * (a Cortex-A7), which is the format's byte order, so the bytes move
 * between the disk and this struct by memcpy. */
struct diskfs_inode {
    uint16_t type;
    uint16_t links;
    uint32_t size;
    uint32_t direct[K_DISKFS_DIRECT];
    uint32_t indirect;
};

#define DIRENT_INODE 16u

/* The bitmap is one block; a disk may have more sectors than that, but
 * this file system manages at most one bit per byte of the bitmap. */
#define BITMAP_BLOCKS (K_BLK_SECTOR * 8u)

static const struct k_blk *s_blk;
static struct {
    uint32_t blocks;
    uint32_t inodes;
    uint32_t first_data;
    uint32_t root;
    uint32_t bitmap;
    uint32_t itable;
    uint32_t tblocks;
} s_sb;
static uint8_t s_bitmap[K_BLK_SECTOR];
static uint8_t s_buf[K_BLK_SECTOR];
static uint8_t s_ind[K_BLK_SECTOR];
/* The name of the entry readdir last handed out: the caller copies it
 * before asking for the next (k_file.c). */
static char s_name[K_DISKFS_DIRENT_NAME];
/* The names handed to vnodes. A vnode keeps its name for as long as a
 * descriptor holds it (k_file.c), and the kernel hands the file system
 * a clean path in a buffer it reuses, so the name is copied into one of
 * these and the next vnode takes the next one: a name is stable until
 * K_DISKFS_NAMES more lookups have happened. */
#define K_DISKFS_NAMES 8u
static char s_names[K_DISKFS_NAMES][K_DISKFS_DIRENT_NAME];
static uint32_t s_name_next;

static const char *keep_name(const char *name)
{
    char *slot = s_names[s_name_next];
    s_name_next = (s_name_next + 1u) % K_DISKFS_NAMES;
    size_t len = strlen(name);
    if (len > K_DISKFS_DIRENT_NAME - 1u) {
        len = K_DISKFS_DIRENT_NAME - 1u;
    }
    memcpy(slot, name, len);
    slot[len] = '\0';
    return slot;
}

static bool diskfs_lookup(const char *path, k_vnode *out);
static bool diskfs_create(const char *path, k_vnode *out);
static bool diskfs_mkdir(const char *path);
static bool diskfs_remove(const char *path, bool directory);
static bool diskfs_link(const char *existing, const char *path);
static bool diskfs_rename(const char *from, const char *to);
static bool diskfs_readdir(const k_vnode *dir, uint32_t index, const char **name);
static int diskfs_read(const k_vnode *file, uint32_t pos, uint8_t *buf, uint32_t n);
static int diskfs_write(k_vnode *file, uint32_t pos, const uint8_t *buf, uint32_t n);
static int diskfs_truncate(k_vnode *file, uint32_t size);
static uint32_t diskfs_size(const k_vnode *file);
static bool diskfs_symlink(const char *target, const char *path);

/* ---------------------------------------------------------- bytes on disk */

static uint32_t get32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void put32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

static int read_block(uint32_t b, uint8_t *buf)
{
    if (b >= s_blk->sectors) {
        return -1;
    }
    return s_blk->read(b, buf);
}

static int write_block(uint32_t b, const uint8_t *buf)
{
    if (b >= s_blk->sectors) {
        return -1;
    }
    return s_blk->write(b, buf);
}

/* ---------------------------------------------------------- the inode table */

/* Copies inode `n` out of the table. -1 when n is out of the table or the
 * disk does not answer. */
static int read_inode(uint32_t n, struct diskfs_inode *ino)
{
    if (n >= s_sb.inodes) {
        return -1;
    }
    uint32_t off = n * K_DISKFS_INODE_SIZE;
    if (read_block(s_sb.itable + off / K_BLK_SECTOR, s_buf) != 0) {
        return -1;
    }
    memcpy(ino, s_buf + off % K_BLK_SECTOR, sizeof(*ino));
    return 0;
}

/* Writes inode `n` back: the table block is read, the inode is replaced
 * in it, and the block is written. */
static int write_inode(uint32_t n, const struct diskfs_inode *ino)
{
    if (n >= s_sb.inodes) {
        return -1;
    }
    uint32_t off = n * K_DISKFS_INODE_SIZE;
    uint32_t b = s_sb.itable + off / K_BLK_SECTOR;
    if (read_block(b, s_buf) != 0) {
        return -1;
    }
    memcpy(s_buf + off % K_BLK_SECTOR, ino, sizeof(*ino));
    return write_block(b, s_buf);
}

/* ---------------------------------------------------------- the block bitmap */

static bool bit_is_set(uint32_t b)
{
    return (s_bitmap[b / 8u] & (uint8_t)(1u << (b % 8u))) != 0u;
}

static void set_bit(uint32_t b)
{
    s_bitmap[b / 8u] |= (uint8_t)(1u << (b % 8u));
}

static void clear_bit(uint32_t b)
{
    s_bitmap[b / 8u] &= (uint8_t)~(1u << (b % 8u));
}

/* Writes the bitmap back to its block. */
static int sync_bitmap(void)
{
    return write_block(s_sb.bitmap, s_bitmap);
}

/* Takes the first free data block, marks it used in the bitmap and on the
 * disk, and fills it with zeros, so no file ever reads what another held.
 * 0 when the disk is full or the disk did not take the write. Uses s_buf. */
static uint32_t alloc_block(void)
{
    for (uint32_t b = s_sb.first_data; b < s_sb.blocks; b++) {
        if (!bit_is_set(b)) {
            set_bit(b);
            if (sync_bitmap() != 0) {
                clear_bit(b);
                return 0u;
            }
            memset(s_buf, 0, sizeof(s_buf));
            if (write_block(b, s_buf) != 0) {
                return 0u;
            }
            return b;
        }
    }
    return 0u;
}

static void free_block(uint32_t b)
{
    if (b >= s_sb.first_data && b < s_sb.blocks) {
        clear_bit(b);
        (void)sync_bitmap();
    }
}

/* Gives up every block of the file: the direct ones, and the ones its
 * indirect block names, then the indirect block itself. */
static void release_blocks(struct diskfs_inode *ino)
{
    for (uint32_t d = 0u; d < K_DISKFS_DIRECT; d++) {
        free_block(ino->direct[d]);
        ino->direct[d] = 0u;
    }
    if (ino->indirect != 0u) {
        if (read_block(ino->indirect, s_ind) == 0) {
            for (uint32_t i = 0u; i < K_DISKFS_INDIRECT; i++) {
                free_block(get32(s_ind + 4u * i));
            }
        }
        free_block(ino->indirect);
        ino->indirect = 0u;
    }
}

/* Takes the first inode of type 0 in the table and writes it as a new
 * inode of `type` with one link and no blocks; 0 when the table is full. */
static uint32_t alloc_inode(uint16_t type)
{
    struct diskfs_inode ino;
    for (uint32_t n = 1u; n < s_sb.inodes; n++) {
        if (read_inode(n, &ino) != 0) {
            return 0u;
        }
        if (ino.type == 0u) {
            memset(&ino, 0, sizeof(ino));
            ino.type = type;
            ino.links = 1u;
            if (write_inode(n, &ino) != 0) {
                return 0u;
            }
            return n;
        }
    }
    return 0u;
}

/* Makes the inode of `n` a file with no links and no blocks: what removing
 * an entry does to the file it named. */
static void free_inode(uint32_t n, struct diskfs_inode *ino)
{
    release_blocks(ino);
    memset(ino, 0, sizeof(*ino));
    (void)write_inode(n, ino);
}

/* ---------------------------------------------------------- blocks of a file */

/* The block holding block index `i` of the file, 0 for a hole or past the
 * end. The indirect block must be in s_ind when i is past the direct
 * blocks (load_indirect). */
static uint32_t file_block(const struct diskfs_inode *ino, uint32_t i)
{
    if (i < K_DISKFS_DIRECT) {
        return ino->direct[i];
    }
    if (ino->indirect == 0u || i >= K_DISKFS_MAX_BLOCKS) {
        return 0u;
    }
    return get32(s_ind + 4u * (i - K_DISKFS_DIRECT));
}

/* Reads the file's indirect block into s_ind. */
static int load_indirect(const struct diskfs_inode *ino)
{
    return read_block(ino->indirect, s_ind);
}

/* ---------------------------------------------------------- directory entries */

/* Whether a directory has an entry of that name; its inode then in *ino. */
static bool child_of(const struct diskfs_inode *dir, const char *name, size_t len, uint32_t *ino)
{
    for (uint32_t d = 0u; d < K_DISKFS_DIRECT && dir->direct[d] != 0u; d++) {
        if (read_block(dir->direct[d], s_buf) != 0) {
            return false;
        }
        for (uint32_t e = 0u; e < K_DISKFS_DIRENTS_PER_BLOCK; e++) {
            uint32_t off = e * K_DISKFS_DIRENT_SIZE;
            if (get32(s_buf + off + DIRENT_INODE) == 0u) {
                continue;
            }
            if (strlen((const char *)s_buf + off) == len && memcmp(s_buf + off, name, len) == 0) {
                *ino = get32(s_buf + off + DIRENT_INODE);
                return true;
            }
        }
    }
    return false;
}

/* The index-th entry of the directory (in block order), its name copied to
 * s_name; false past the last one. */
static bool dirent_at(const struct diskfs_inode *dir, uint32_t index)
{
    uint32_t n = 0u;
    for (uint32_t d = 0u; d < K_DISKFS_DIRECT && dir->direct[d] != 0u; d++) {
        if (read_block(dir->direct[d], s_buf) != 0) {
            return false;
        }
        for (uint32_t e = 0u; e < K_DISKFS_DIRENTS_PER_BLOCK; e++) {
            uint32_t off = e * K_DISKFS_DIRENT_SIZE;
            if (get32(s_buf + off + DIRENT_INODE) == 0u) {
                continue;
            }
            if (n == index) {
                memcpy(s_name, s_buf + off, K_DISKFS_DIRENT_NAME);
                s_name[K_DISKFS_DIRENT_NAME - 1u] = '\0';
                return true;
            }
            n++;
        }
    }
    return false;
}

/* Puts an entry of `name` (at most K_VFS_NAME_MAX characters) naming inode
 * `ino` in the first free slot of the directory, or in a new block when
 * every slot is taken; the directory's inode is written back. False when
 * the directory is full, the disk is full or the disk did not take the
 * write; nothing is changed then. */
static bool dirent_add(uint32_t dir_n, struct diskfs_inode *dir, const char *name, size_t len, uint32_t ino)
{
    for (uint32_t d = 0u; d < K_DISKFS_DIRECT; d++) {
        if (dir->direct[d] == 0u) {
            uint32_t b = alloc_block();
            if (b == 0u) {
                return false;
            }
            dir->direct[d] = b;
            dir->size += K_BLK_SECTOR;
            if (write_inode(dir_n, dir) != 0) {
                return false;
            }
        }
        if (read_block(dir->direct[d], s_buf) != 0) {
            return false;
        }
        for (uint32_t e = 0u; e < K_DISKFS_DIRENTS_PER_BLOCK; e++) {
            uint32_t off = e * K_DISKFS_DIRENT_SIZE;
            if (get32(s_buf + off + DIRENT_INODE) != 0u) {
                continue;
            }
            memset(s_buf + off, 0, K_DISKFS_DIRENT_NAME);
            memcpy(s_buf + off, name, len);
            put32(s_buf + off + DIRENT_INODE, ino);
            return write_block(dir->direct[d], s_buf) == 0;
        }
    }
    return false;   /* every block is full */
}

/* Makes the entry of `name` free (inode 0), leaving the rest of the block
 * as it is. */
static bool dirent_remove(struct diskfs_inode *dir, const char *name, size_t len)
{
    for (uint32_t d = 0u; d < K_DISKFS_DIRECT && dir->direct[d] != 0u; d++) {
        if (read_block(dir->direct[d], s_buf) != 0) {
            return false;
        }
        for (uint32_t e = 0u; e < K_DISKFS_DIRENTS_PER_BLOCK; e++) {
            uint32_t off = e * K_DISKFS_DIRENT_SIZE;
            if (get32(s_buf + off + DIRENT_INODE) == 0u) {
                continue;
            }
            if (strlen((const char *)s_buf + off) == len && memcmp(s_buf + off, name, len) == 0) {
                memset(s_buf + off, 0, K_DISKFS_DIRENT_SIZE);
                return write_block(dir->direct[d], s_buf) == 0;
            }
        }
    }
    return false;
}

/* ---------------------------------------------------------- walking a path */

/* The inode the path below the mount point names; "" is the root. Every
 * component before the last must be a directory. */
static bool walk(const char *path, uint32_t *ino_n, struct diskfs_inode *ino)
{
    uint32_t n = s_sb.root;
    if (read_inode(n, ino) != 0) {
        return false;
    }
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
        if (ino->type != 1u) {
            return false;
        }
        if (!child_of(ino, start, len, &n)) {
            return false;
        }
        if (read_inode(n, ino) != 0) {
            return false;
        }
    }
    *ino_n = n;
    return true;
}

/* The directory the last component of the path is in, and that
 * component; false when a component before the last is not a directory or
 * the path has no component (the mount point). */
static bool parent_of(const char *path, uint32_t *dir_n, struct diskfs_inode *dir,
                       const char **last, size_t *len)
{
    uint32_t n = s_sb.root;
    if (read_inode(n, dir) != 0) {
        return false;
    }
    const char *p = path;
    for (;;) {
        while (*p == '/') {
            p++;
        }
        const char *start = p;
        while (*p != '\0' && *p != '/') {
            p++;
        }
        if (start == p) {
            return false;
        }
        const char *q = p;
        while (*q == '/') {
            q++;
        }
        if (*q == '\0') {
            if (dir->type != 1u) {
                return false;
            }
            *dir_n = n;
            *last = start;
            *len = (size_t)(p - start);
            return true;
        }
        size_t clen = (size_t)(p - start);
        if (!(clen == 1u && start[0] == '.')) {
            if (dir->type != 1u) {
                return false;
            }
            if (!child_of(dir, start, clen, &n)) {
                return false;
            }
            if (read_inode(n, dir) != 0) {
                return false;
            }
        }
        p = q;
    }
}

/* ---------------------------------------------------------- vnodes */

static void vnode_of(k_vnode *out, const char *name, uint32_t n, const struct diskfs_inode *ino)
{
    k_vnode_init(out, keep_name(name));
    out->fs_data = (void *)(uintptr_t)n;
    if (ino->type == 1u) {
        out->kind = K_VNODE_DIR;
        out->readdir = diskfs_readdir;
        return;
    }
    if (ino->type == 3u) {
        /* A symbolic link: its bytes (the target) are in its first
         * block, and nothing may write it. */
        out->kind = K_VNODE_LINK;
        out->size = ino->size;
        out->read = diskfs_read;
        return;
    }
    out->kind = K_VNODE_FILE;
    out->size = ino->size;
    out->read = diskfs_read;
    out->write = diskfs_write;
    out->truncate = diskfs_truncate;
    out->size_fn = diskfs_size;
}

/* The last component of a clean path, or the mount point's name when
 * there is none. */
static const char *last_component(const char *path)
{
    const char *last = path;
    bool found = false;
    const char *p = path;
    while (*p != '\0') {
        while (*p == '/') {
            p++;
        }
        if (*p != '\0') {
            last = p;
            found = true;
        }
        while (*p != '\0' && *p != '/') {
            p++;
        }
    }
    return found ? last : K_DISKFS_MOUNT;
}

static bool diskfs_lookup(const char *path, k_vnode *out)
{
    bool prev = hal_critical_enter();
    uint32_t n;
    struct diskfs_inode ino;
    bool ok = walk(path, &n, &ino);
    if (ok) {
        vnode_of(out, last_component(path), n, &ino);
    }
    hal_critical_exit(prev);
    return ok;
}

static bool diskfs_create(const char *path, k_vnode *out)
{
    bool prev = hal_critical_enter();
    const char *last;
    size_t len;
    uint32_t dir_n;
    struct diskfs_inode dir;
    uint32_t n = 0u;
    struct diskfs_inode ino;
    bool ok = false;
    if (parent_of(path, &dir_n, &dir, &last, &len) &&
        len > 0u && len <= K_VFS_NAME_MAX && !(len == 1u && last[0] == '.') &&
        !(len == 2u && last[0] == '.' && last[1] == '.')) {
        uint32_t found;
        if (!child_of(&dir, last, len, &found)) {
            n = alloc_inode(2u);
            if (n != 0u && dirent_add(dir_n, &dir, last, len, n)) {
                ok = read_inode(n, &ino) == 0;
            } else if (n != 0u) {
                /* The entry did not go in: the inode is not left taken. */
                (void)read_inode(n, &ino);
                free_inode(n, &ino);
                n = 0u;
            }
        }
    }
    if (ok) {
        vnode_of(out, last, n, &ino);
    }
    hal_critical_exit(prev);
    return ok;
}

static bool diskfs_mkdir(const char *path)
{
    bool prev = hal_critical_enter();
    const char *last;
    size_t len;
    uint32_t dir_n;
    struct diskfs_inode dir;
    bool ok = false;
    if (parent_of(path, &dir_n, &dir, &last, &len) &&
        len > 0u && len <= K_VFS_NAME_MAX && !(len == 1u && last[0] == '.') &&
        !(len == 2u && last[0] == '.' && last[1] == '.')) {
        uint32_t found;
        if (!child_of(&dir, last, len, &found)) {
            uint32_t n = alloc_inode(1u);
            if (n != 0u) {
                /* A directory starts with one empty block. */
                uint32_t b = alloc_block();
                struct diskfs_inode ino;
                if (b != 0u && read_inode(n, &ino) == 0) {
                    ino.direct[0] = b;
                    ino.size = K_BLK_SECTOR;
                    ok = write_inode(n, &ino) == 0 && dirent_add(dir_n, &dir, last, len, n);
                }
                if (!ok && n != 0u) {
                    (void)read_inode(n, &ino);
                    free_inode(n, &ino);
                }
            }
        }
    }
    hal_critical_exit(prev);
    return ok;
}

static bool diskfs_remove(const char *path, bool directory)
{
    bool prev = hal_critical_enter();
    const char *last;
    size_t len;
    uint32_t dir_n;
    struct diskfs_inode dir;
    uint32_t n = 0u;
    struct diskfs_inode ino;
    bool ok = false;
    if (parent_of(path, &dir_n, &dir, &last, &len) && child_of(&dir, last, len, &n) &&
        read_inode(n, &ino) == 0 && (ino.type == 1u) == directory) {
        ok = true;
        if (directory) {
            /* Only an empty directory goes: no entry in any of its blocks. */
            uint32_t any = 0u;
            for (uint32_t d = 0u; d < K_DISKFS_DIRECT && ino.direct[d] != 0u && ok; d++) {
                if (read_block(ino.direct[d], s_buf) != 0) {
                    ok = false;
                    break;
                }
                for (uint32_t e = 0u; e < K_DISKFS_DIRENTS_PER_BLOCK; e++) {
                    any += get32(s_buf + e * K_DISKFS_DIRENT_SIZE + DIRENT_INODE) != 0u ? 1u : 0u;
                }
            }
            ok = ok && any == 0u;
        }
        if (ok && dirent_remove(&dir, last, len)) {
            if (ino.links > 1u) {
                ino.links--;
                (void)write_inode(n, &ino);
            } else {
                free_inode(n, &ino);
            }
        } else {
            ok = false;
        }
    }
    hal_critical_exit(prev);
    return ok;
}

/* Whether a clean path is a name one may make: not empty, "." or "..",
 * and within the entry's name limit. */
static bool name_ok(const char *last, size_t len)
{
    return len > 0u && len <= K_VFS_NAME_MAX && !(len == 1u && last[0] == '.') &&
           !(len == 2u && last[0] == '.' && last[1] == '.');
}

/* Whether the directory has any entry at all. */
static bool dir_is_empty(const struct diskfs_inode *dir)
{
    for (uint32_t d = 0u; d < K_DISKFS_DIRECT && dir->direct[d] != 0u; d++) {
        if (read_block(dir->direct[d], s_buf) != 0) {
            return false;
        }
        for (uint32_t e = 0u; e < K_DISKFS_DIRENTS_PER_BLOCK; e++) {
            if (get32(s_buf + e * K_DISKFS_DIRENT_SIZE + DIRENT_INODE) != 0u) {
                return false;
            }
        }
    }
    return true;
}

/* Removes the entry of a file without touching the inode's blocks: a
 * link fewer, and the inode itself only at the last one. */
static void unlink_inode(uint32_t n, struct diskfs_inode *ino)
{
    if (ino->links > 1u) {
        ino->links--;
        (void)write_inode(n, ino);
    } else {
        free_inode(n, ino);
    }
}

/* Whether `path` is `dir` or inside it (both clean paths within the
 * mount point). */
static bool inside_or_same(const char *path, const char *dir)
{
    size_t n = strlen(dir);
    return memcmp(path, dir, n) == 0 && (path[n] == '\0' || path[n] == '/');
}

static bool diskfs_link(const char *existing, const char *path)
{
    bool prev = hal_critical_enter();
    uint32_t n = 0u;
    struct diskfs_inode ino;
    const char *last;
    size_t len;
    uint32_t dir_n = 0u;
    struct diskfs_inode dir;
    bool ok = walk(existing, &n, &ino) && ino.type == 2u &&
              parent_of(path, &dir_n, &dir, &last, &len) && name_ok(last, len);
    uint32_t found;
    if (ok && child_of(&dir, last, len, &found)) {
        ok = false;
    }
    /* The entry goes in first; a link more is written once it is in. */
    if (ok && dirent_add(dir_n, &dir, last, len, n)) {
        ino.links++;
        (void)write_inode(n, &ino);
    } else {
        ok = false;
    }
    hal_critical_exit(prev);
    return ok;
}

/* A symbolic link is an inode of type 3 whose first block holds the
 * target as text (size its length): read through the vnode, and removed
 * like a file (the block goes with the inode). */
static bool diskfs_symlink(const char *target, const char *path)
{
    bool prev = hal_critical_enter();
    const char *last;
    size_t len;
    uint32_t dir_n = 0u;
    struct diskfs_inode dir;
    size_t tlen = strlen(target);
    bool ok = false;
    if (parent_of(path, &dir_n, &dir, &last, &len) && name_ok(last, len) && tlen != 0u &&
        tlen <= K_BLK_SECTOR) {
        uint32_t found;
        if (!child_of(&dir, last, len, &found)) {
            uint32_t n = alloc_inode(3u);
            uint32_t b = n != 0u ? alloc_block() : 0u;
            struct diskfs_inode ino;
            if (b != 0u && read_inode(n, &ino) == 0) {
                memset(s_buf, 0, sizeof(s_buf));
                memcpy(s_buf, target, tlen);
                ino.direct[0] = b;
                ino.size = (uint32_t)tlen;
                ok = write_block(b, s_buf) == 0 && write_inode(n, &ino) == 0 &&
                     dirent_add(dir_n, &dir, last, len, n);
            }
            if (!ok && n != 0u) {
                (void)read_inode(n, &ino);
                free_inode(n, &ino);
            }
        }
    }
    hal_critical_exit(prev);
    return ok;
}

static bool diskfs_rename(const char *from, const char *to)
{
    bool prev = hal_critical_enter();
    uint32_t n = 0u;
    struct diskfs_inode ino;
    const char *flast;
    size_t flen;
    uint32_t fdir_n = 0u;
    struct diskfs_inode fdir;
    const char *tlast;
    size_t tlen;
    uint32_t tdir_n = 0u;
    struct diskfs_inode tdir;
    bool ok = walk(from, &n, &ino) && parent_of(from, &fdir_n, &fdir, &flast, &flen) &&
              parent_of(to, &tdir_n, &tdir, &tlast, &tlen) && name_ok(tlast, tlen);
    if (ok && ino.type == 1u && inside_or_same(to, from)) {
        ok = false;   /* a directory does not go into itself */
    }
    if (ok) {
        uint32_t tn;
        struct diskfs_inode tino;
        if (child_of(&tdir, tlast, tlen, &tn)) {
            /* What `to` names goes first. A directory is replaced by an
             * empty directory alone; the same entry is already there. */
            if (tn == n && tdir_n == fdir_n) {
                hal_critical_exit(prev);
                return true;
            }
            ok = read_inode(tn, &tino) == 0 && ((tino.type == 1u) == (ino.type == 1u)) &&
                 (tino.type != 1u || dir_is_empty(&tino));
            if (ok && dirent_remove(&tdir, tlast, tlen)) {
                unlink_inode(tn, &tino);
            } else {
                ok = false;
            }
        }
        /* The new name goes in before the old one goes, so a failure
         * leaves the file reachable (under both names at worst). */
        if (ok && dirent_add(tdir_n, &tdir, tlast, tlen, n)) {
            if (tdir_n == fdir_n) {
                fdir = tdir;   /* one directory: the copy dirent_add changed */
            }
            ok = dirent_remove(&fdir, flast, flen);
        } else {
            ok = false;
        }
    }
    hal_critical_exit(prev);
    return ok;
}

static bool diskfs_readdir(const k_vnode *dir, uint32_t index, const char **name)
{
    bool prev = hal_critical_enter();
    struct diskfs_inode ino;
    bool ok = read_inode((uint32_t)(uintptr_t)dir->fs_data, &ino) == 0 && ino.type == 1u &&
              dirent_at(&ino, index);
    if (ok) {
        *name = s_name;
    }
    hal_critical_exit(prev);
    return ok;
}

static int diskfs_read(const k_vnode *file, uint32_t pos, uint8_t *buf, uint32_t n)
{
    bool prev = hal_critical_enter();
    struct diskfs_inode ino;
    int done = -1;
    if (read_inode((uint32_t)(uintptr_t)file->fs_data, &ino) == 0 && (ino.type == 2u || ino.type == 3u)) {
        uint32_t end = pos + n;
        if (end > ino.size || end < pos) {
            end = ino.size;
        }
        done = 0;
        bool ind_loaded = false;
        while (pos < end) {
            uint32_t i = pos / K_BLK_SECTOR;
            if (i >= K_DISKFS_DIRECT && !ind_loaded) {
                ind_loaded = true;
                if (ino.indirect != 0u && load_indirect(&ino) != 0) {
                    break;
                }
            }
            uint32_t off = pos % K_BLK_SECTOR;
            uint32_t take = K_BLK_SECTOR - off;
            if (take > end - pos) {
                take = end - pos;
            }
            uint32_t b = file_block(&ino, i);
            if (b == 0u) {
                memset(buf + done, 0, take);   /* a hole reads as zero */
            } else if (read_block(b, s_buf) != 0) {
                break;
            } else {
                memcpy(buf + done, s_buf + off, take);
            }
            done += (int)take;
            pos += take;
        }
    }
    hal_critical_exit(prev);
    return done;
}

static int diskfs_write(k_vnode *file, uint32_t pos, const uint8_t *buf, uint32_t n)
{
    bool prev = hal_critical_enter();
    uint32_t n_ino = (uint32_t)(uintptr_t)file->fs_data;
    struct diskfs_inode ino;
    int done = -1;
    uint32_t end = pos + n;
    if (read_inode(n_ino, &ino) == 0 && ino.type == 2u && end >= pos && end <= K_DISKFS_MAX_FILE) {
        uint32_t last = (end == 0u) ? 0u : (end - 1u) / K_BLK_SECTOR;
        bool ok = true;
        /* Every block the write touches is taken before a byte is copied,
         * so a disk that fills up leaves the file as it was. */
        bool ind_loaded = ino.indirect != 0u;
        if (ind_loaded) {
            ok = load_indirect(&ino) == 0;
        }
        for (uint32_t i = pos / K_BLK_SECTOR; ok && i <= last; i++) {
            if (file_block(&ino, i) == 0u) {
                uint32_t b = alloc_block();
                if (b == 0u) {
                    ok = false;
                    break;
                }
                if (i < K_DISKFS_DIRECT) {
                    ino.direct[i] = b;
                } else {
                    if (!ind_loaded) {
                        uint32_t ind = alloc_block();
                        if (ind == 0u) {
                            free_block(b);
                            ok = false;
                            break;
                        }
                        ino.indirect = ind;
                        memset(s_ind, 0, sizeof(s_ind));
                        ind_loaded = true;
                    }
                    put32(s_ind + 4u * (i - K_DISKFS_DIRECT), b);
                }
            }
        }
        /* The inode is written once the blocks are known to be taken, and
         * the indirect block after that: an inode naming a block is worse
         * than a block nobody names. */
        ok = ok && write_inode(n_ino, &ino) == 0;
        if (ok && ino.indirect != 0u) {
            ok = write_block(ino.indirect, s_ind) == 0;
        }
        if (ok) {
            done = 0;
            while (pos < end) {
                uint32_t i = pos / K_BLK_SECTOR;
                uint32_t off = pos % K_BLK_SECTOR;
                uint32_t take = K_BLK_SECTOR - off;
                if (take > end - pos) {
                    take = end - pos;
                }
                uint32_t b = file_block(&ino, i);
                if (off == 0u && take == K_BLK_SECTOR) {
                    memcpy(s_buf, buf + done, K_BLK_SECTOR);
                } else {
                    /* A block that is not written whole is read, changed
                     * where the write falls and written back. */
                    if (read_block(b, s_buf) != 0) {
                        break;
                    }
                    memcpy(s_buf + off, buf + done, take);
                }
                if (write_block(b, s_buf) != 0) {
                    break;
                }
                done += (int)take;
                pos += take;
            }
            if (end > ino.size) {
                ino.size = end;
                file->size = end;
                (void)write_inode(n_ino, &ino);
            }
        }
    }
    hal_critical_exit(prev);
    return done;
}

/* The inode's size (k_vfs_size_fn). */
static uint32_t diskfs_size(const k_vnode *file)
{
    bool prev = hal_critical_enter();
    uint32_t n_ino = (uint32_t)(uintptr_t)file->fs_data;
    struct diskfs_inode ino;
    uint32_t size = file->size;
    if (read_inode(n_ino, &ino) == 0 && ino.type == 2u) {
        size = ino.size;
    }
    hal_critical_exit(prev);
    return size;
}

static int diskfs_truncate(k_vnode *file, uint32_t size)
{
    bool prev = hal_critical_enter();
    uint32_t n_ino = (uint32_t)(uintptr_t)file->fs_data;
    struct diskfs_inode ino;
    int r = -1;
    if (size > K_DISKFS_MAX_FILE) {
        hal_critical_exit(prev);
        return -1;
    }
    if (read_inode(n_ino, &ino) == 0 && ino.type == 2u) {
        /* The blocks the first `size` bytes are in stay; the rest go.
         * The last block that stays is read and zeroed past `size`, so a
         * file made longer again later is zero there, not what an older
         * file left in the block. */
        uint32_t keep = (size + K_BLK_SECTOR - 1u) / K_BLK_SECTOR;
        bool ind_loaded = ino.indirect != 0u;
        if (ind_loaded && load_indirect(&ino) != 0) {
            hal_critical_exit(prev);
            return -1;
        }
        for (uint32_t i = 0u; i < K_DISKFS_DIRECT; i++) {
            if (i >= keep && ino.direct[i] != 0u) {
                free_block(ino.direct[i]);
                ino.direct[i] = 0u;
            }
        }
        if (ind_loaded) {
            bool any = false;
            for (uint32_t i = 0u; i < K_DISKFS_INDIRECT; i++) {
                uint32_t b = get32(s_ind + 4u * i);
                if (i + K_DISKFS_DIRECT >= keep && b != 0u) {
                    free_block(b);
                    put32(s_ind + 4u * i, 0u);
                }
                any = any || get32(s_ind + 4u * i) != 0u;
            }
            if (!any) {
                free_block(ino.indirect);
                ino.indirect = 0u;
            } else if (write_block(ino.indirect, s_ind) != 0) {
                hal_critical_exit(prev);
                return -1;
            }
        }
        if (size != 0u && (size % K_BLK_SECTOR) != 0u) {
            uint32_t last = file_block(&ino, (size - 1u) / K_BLK_SECTOR);
            if (last != 0u && read_block(last, s_buf) == 0) {
                memset(s_buf + (size % K_BLK_SECTOR), 0, K_BLK_SECTOR - (size % K_BLK_SECTOR));
                (void)write_block(last, s_buf);
            }
        }
        ino.size = size;
        file->size = size;
        r = write_inode(n_ino, &ino);
    }
    hal_critical_exit(prev);
    return r;
}

/* ---------------------------------------------------------- mount */

static bool read_superblock(void)
{
    if (read_block(0u, s_buf) != 0) {
        return false;
    }
    if (memcmp(s_buf + SB_MAGIC, K_DISKFS_MAGIC, sizeof(K_DISKFS_MAGIC)) != 0 ||
        get32(s_buf + SB_VERSION) != K_DISKFS_VERSION) {
        return false;
    }
    s_sb.blocks = get32(s_buf + SB_BLOCKS);
    s_sb.inodes = get32(s_buf + SB_INODES);
    s_sb.first_data = get32(s_buf + SB_FIRST);
    s_sb.root = get32(s_buf + SB_ROOT);
    s_sb.bitmap = get32(s_buf + SB_BITMAP);
    s_sb.itable = get32(s_buf + SB_ITABLE);
    s_sb.tblocks = get32(s_buf + SB_TBLOCKS);
    /* What this code can mount: the bitmap covers the disk, the table
     * holds the inodes, the data starts after both, and the disk is as
     * large as the superblock says. */
    return s_sb.blocks >= s_sb.first_data && s_sb.blocks <= BITMAP_BLOCKS &&
           s_sb.blocks <= s_blk->sectors && s_sb.inodes > s_sb.root && s_sb.root != 0u &&
           s_sb.inodes * K_DISKFS_INODE_SIZE <= s_sb.tblocks * K_BLK_SECTOR &&
           s_sb.itable + s_sb.tblocks <= s_sb.first_data && s_sb.bitmap < s_sb.first_data;
}

bool k_diskfs_mount(const char *blk_name, uint32_t *blocks, uint32_t *inodes)
{
    s_blk = k_blk_find(blk_name);
    if (s_blk == NULL || s_blk->write == NULL) {
        return false;
    }
    s_name_next = 0u;
    if (!read_superblock() || read_block(s_sb.bitmap, s_bitmap) != 0) {
        return false;
    }
    if (blocks != NULL) {
        *blocks = s_sb.blocks;
    }
    if (inodes != NULL) {
        *inodes = s_sb.inodes;
    }
    return k_vfs_mount(K_DISKFS_MOUNT, diskfs_lookup, diskfs_create, diskfs_mkdir, diskfs_remove,
                       diskfs_link, diskfs_rename, diskfs_symlink);
}
