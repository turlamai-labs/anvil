/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * Walking the records. The image is read with care the way a kernel
 * reads a disk: every length is checked against what is left of the
 * stream before it is used, so a corrupt image stops at "no such file"
 * instead of reading past the array.
 */

#include <lib/string.h>

#include <kernel/unix/k_romfs.h>
#include <kernel/unix/k_vfs.h>

static const uint8_t *s_image;
static uint32_t s_size;

static uint32_t le32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
           ((uint32_t)p[3] << 24);
}

static uint32_t align4(uint32_t n)
{
    return (n + 3u) & ~3u;
}

static bool romfs_readdir(const k_vnode *dir, uint32_t index, const char **name);

/* A file's bytes are in the image, in one array: a read is a copy out of
 * it, bounded by the size the record gave. */
static int romfs_read(const k_vnode *file, uint32_t pos, uint8_t *buf, uint32_t n)
{
    uint32_t left = file->size - pos;
    uint32_t take = n < left ? n : left;
    memcpy(buf, file->data + pos, take);
    return (int)take;
}

/* The header of the record at `off` in the stream, or false at the end
 * of the stream (the zero record) or on a length past the stream. */
static bool record_at(const uint8_t *img, uint32_t size, uint32_t off, uint8_t *kind,
                      uint32_t *name_len, uint32_t *data_size, uint32_t *data_off)
{
    if (off + 8u > size) {
        return false;
    }
    const uint8_t *rec = img + off;
    if (rec[0] != K_ROMFS_MAGIC0 || (rec[1] != K_ROMFS_FILE && rec[1] != K_ROMFS_DIR)) {
        return false;   /* the end record, or not a record */
    }
    *kind = rec[1];
    *name_len = (uint32_t)rec[2] | ((uint32_t)rec[3] << 8);
    *data_size = le32(rec + 4);
    uint32_t name_pad = align4(*name_len);
    if (*name_len == 0u || name_pad > 64u || off + 8u + name_pad > size ||
        *data_size > size - (off + 8u + name_pad)) {
        return false;   /* corrupt: a length past the stream */
    }
    *data_off = off + 8u + name_pad;
    return true;
}

/* Compares n characters; a record's name is NUL-terminated at exactly
 * the length in its header (checked in record_at), so n bytes suffice. */
static bool name_equals(const char *a, const char *b, uint32_t n)
{
    for (uint32_t i = 0u; i < n; i++) {
        if (a[i] != b[i]) {
            return false;
        }
    }
    return true;
}

/* The entry of the stream named `name` (name_len characters; the image's
 * names are NUL-terminated, so a length compare is exact). Fills *out
 * with the entry; false when there is none. */
static bool stream_find(const uint8_t *img, uint32_t size, const char *name, uint32_t name_len,
                        k_vnode *out)
{
    uint32_t off = 0u;
    for (;;) {
        uint8_t kind;
        uint32_t nl, data_size, data_off;
        if (!record_at(img, size, off, &kind, &nl, &data_size, &data_off)) {
            return false;
        }
        const char *rec_name = (const char *)(img + off + 8u);
        if (nl == name_len + 1u && name_equals(rec_name, name, name_len)) {
            out->name = rec_name;
            out->data = img + data_off;
            out->size = data_size;
            out->readdir = NULL;
            out->read = NULL;
            out->write = NULL;
            if (kind == K_ROMFS_DIR) {
                out->kind = K_VNODE_DIR;
                out->readdir = romfs_readdir;
            } else {
                out->kind = K_VNODE_FILE;
                out->read = romfs_read;
            }
            return true;
        }
        off = data_off + align4(data_size);
    }
}

static bool romfs_readdir(const k_vnode *dir, uint32_t index, const char **name)
{
    uint32_t off = 0u;
    for (uint32_t i = 0u; ; i++) {
        uint8_t kind;
        uint32_t nl, data_size, data_off;
        if (!record_at(dir->data, dir->size, off, &kind, &nl, &data_size, &data_off)) {
            return false;
        }
        if (i == index) {
            *name = (const char *)(dir->data + off + 8u);
            return true;
        }
        off = data_off + align4(data_size);
    }
}

static bool romfs_lookup(const char *path, k_vnode *out)
{
    const uint8_t *img = s_image;
    uint32_t size = s_size;
    const char *p = path;
    if (*p == '\0') {
        /* "/bin" itself: the image, a directory. */
        out->kind = K_VNODE_DIR;
        out->name = K_ROMFS_MOUNT;
        out->data = img;
        out->size = size;
        out->readdir = romfs_readdir;
        return true;
    }
    for (;;) {
        const char *comp = p;
        while (*p != '\0' && *p != '/') {
            p++;
        }
        uint32_t len = (uint32_t)(p - comp);
        if (!stream_find(img, size, comp, len, out)) {
            return false;
        }
        if (*p == '\0') {
            return true;
        }
        /* More to resolve: this entry must be a directory, and the next
         * component is looked up in its stream. */
        if (out->kind != K_VNODE_DIR) {
            return false;
        }
        img = out->data;
        size = out->size;
        p++;
    }
}

bool k_romfs_mount(const uint8_t *image, uint32_t size)
{
    if (size < 8u || image[0] != K_ROMFS_MAGIC0 ||
        (image[1] != K_ROMFS_FILE && image[1] != K_ROMFS_DIR)) {
        return false;
    }
    s_image = image;
    s_size = size;
    return k_vfs_mount(K_ROMFS_MOUNT, romfs_lookup, NULL);
}
