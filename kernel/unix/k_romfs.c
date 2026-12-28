/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * Walking the records. The image is read with care the way a kernel
 * reads a disk: every length is checked against what is left of the
 * image before it is used, so a corrupt image stops at "no such file"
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

static bool romfs_lookup(const char *name, k_vnode *out)
{
    uint32_t off = 0u;
    while (off + 8u <= s_size) {
        const uint8_t *rec = s_image + off;
        if (rec[0] != K_ROMFS_MAGIC0 || rec[1] != K_ROMFS_MAGIC1) {
            return false;
        }
        uint32_t name_len = (uint32_t)rec[2] | ((uint32_t)rec[3] << 8);
        uint32_t size = le32(rec + 4);
        if (name_len == 0u) {
            return false;   /* the end record */
        }
        if (name_len > 64u || off + 8u + align4(name_len) + size > s_size) {
            return false;   /* corrupt: a length past the image */
        }
        const char *rec_name = (const char *)(rec + 8u);
        uint32_t data = off + 8u + align4(name_len);
        if (strcmp(rec_name, name) == 0) {
            out->kind = K_VNODE_FILE;
            out->name = rec_name;
            out->data = s_image + data;
            out->size = size;
            return true;
        }
        off = data + align4(size);
    }
    return false;
}

bool k_romfs_mount(const uint8_t *image, uint32_t size)
{
    if (size < 8u || image[0] != K_ROMFS_MAGIC0 || image[1] != K_ROMFS_MAGIC1) {
        return false;
    }
    s_image = image;
    s_size = size;
    return k_vfs_mount(K_ROMFS_MOUNT, romfs_lookup);
}
