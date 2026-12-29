/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * ELF loader (see k_elf.h). The parts of the ELF format this file needs,
 * as the System V ABI for 32-bit architectures defines them; nothing
 * else of the format is read.
 */

#include <inttypes.h>

#include <unix/kernel/k_elf.h>
#include <unix/kernel/k_page.h>

#include <hal/hal.h>

#include <lib/string.h>

#define ELF_MAGIC 0x464c457fu      /* the four bytes 7f 45 4c 46 ("\x7fELF") */
#define ELF_CLASS32 1u
#define ELF_DATA_LE 1u
#define ET_EXEC 2u
#define EM_ARM 40u
#define PT_LOAD 1u

/* File header, 52 bytes. */
struct elf32_ehdr {
    uint8_t e_ident[16];
    uint16_t e_type;
    uint16_t e_machine;
    uint32_t e_version;
    uint32_t e_entry;
    uint32_t e_phoff;
    uint32_t e_shoff;
    uint32_t e_flags;
    uint16_t e_ehsize;
    uint16_t e_phentsize;
    uint16_t e_phnum;
};

/* Program header, 32 bytes. */
struct elf32_phdr {
    uint32_t p_type;
    uint32_t p_offset;
    uint32_t p_vaddr;
    uint32_t p_paddr;
    uint32_t p_filesz;
    uint32_t p_memsz;
    uint32_t p_flags;
    uint32_t p_align;
};

static uint32_t le32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
           ((uint32_t)p[3] << 24);
}

static uint16_t le16(const uint8_t *p)
{
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

bool k_elf_check(const uint8_t *image, size_t size, k_elf_info *info)
{
    k_elf_info scratch;
    if (info == NULL) {
        info = &scratch;
    }
    info->entry = 0;
    info->segments = 0;
    info->bytes = 0;

    if (size < sizeof(struct elf32_ehdr)) {
        k_printf("elf: %" PRIu32 " bytes is shorter than a header\n", (uint32_t)size);
        return false;
    }
    uint32_t magic = le32(image);
    if (magic != ELF_MAGIC || image[4] != ELF_CLASS32 || image[5] != ELF_DATA_LE) {
        k_printf("elf: not a 32-bit little-endian ELF (magic %#" PRIx32 ")\n", magic);
        return false;
    }
    if (le16(image + 16) != ET_EXEC) {
        k_printf("elf: not an executable (type %" PRIu16 ")\n", le16(image + 16));
        return false;
    }
    if (le16(image + 18) != EM_ARM) {
        k_printf("elf: not for ARM (machine %" PRIu16 ")\n", le16(image + 18));
        return false;
    }
    uint32_t entry = le32(image + 24);
    uint32_t phoff = le32(image + 28);
    uint16_t phentsize = le16(image + 42);
    uint16_t phnum = le16(image + 44);

    if (phentsize < sizeof(struct elf32_phdr)) {
        k_printf("elf: program header entry %" PRIu16 " bytes\n", phentsize);
        return false;
    }
    /* The whole program header table must be inside the file before any
     * entry of it is read. */
    if ((uint64_t)phoff + (uint64_t)phentsize * phnum > size) {
        k_printf("elf: program header table outside the file\n");
        return false;
    }

    /* Every segment is checked before any is mapped: a caller that has
     * to give up an old image first (exec) must know the new one loads. */
    for (uint16_t i = 0; i < phnum; i++) {
        const uint8_t *ph = image + phoff + (uint32_t)i * phentsize;
        if (le32(ph) != PT_LOAD) {
            continue;
        }
        uint32_t offset = le32(ph + 4);
        uint32_t filesz = le32(ph + 16);
        uint32_t memsz = le32(ph + 20);
        if ((uint64_t)offset + filesz > size) {
            k_printf("elf: segment %" PRIu16 " outside the file\n", i);
            return false;
        }
        if (memsz < filesz) {
            k_printf("elf: segment %" PRIu16 " smaller in memory than in the file\n", i);
            return false;
        }
        info->segments++;
        info->bytes += filesz;
    }
    info->entry = entry;
    return true;
}

/* Walks the program headers of an image whose headers are in `image` and
 * hands every loadable segment to `segment`: its bytes in memory when
 * `read` is NULL (the whole image is `image`), or its place in the file
 * when the bytes come through `read`. */
static bool load_segments(const uint8_t *image, k_elf_read_fn read, k_elf_segment_fn segment,
                          void *ctx)
{
    uint32_t phoff = le32(image + 28);
    uint16_t phentsize = le16(image + 42);
    uint16_t phnum = le16(image + 44);
    for (uint16_t i = 0; i < phnum; i++) {
        const uint8_t *ph = image + phoff + (uint32_t)i * phentsize;
        if (le32(ph) != PT_LOAD) {
            continue;
        }
        uint32_t offset = le32(ph + 4);
        uint32_t vaddr = le32(ph + 8);
        uint32_t filesz = le32(ph + 16);
        uint32_t memsz = le32(ph + 20);
        const uint8_t *src = (read == NULL) ? image + offset : NULL;
        if (!segment(ctx, vaddr, offset, src, filesz, memsz)) {
            return false;
        }
    }
    return true;
}

bool k_elf_load(const uint8_t *image, size_t size, k_elf_segment_fn segment, void *ctx,
                k_elf_info *info)
{
    if (!k_elf_check(image, size, info)) {
        return false;
    }
    return load_segments(image, NULL, segment, ctx);
}

/* Reads the headers of a program through `read` into one page of the
 * arena and copies them to `head` (a page): the ELF header and the
 * program headers, which a program of this kernel's size keeps within
 * the first page. False when the file is shorter than its headers. */
static bool read_headers(k_elf_read_fn read, void *rctx, uint32_t size, uint8_t *head)
{
    uint32_t pa = k_page_alloc();
    uint8_t *page = k_page_kernel_va(pa);
    int got = read(rctx, 0u, page, K_PAGE);
    bool ok = got > 0;
    if (ok) {
        memcpy(head, page, (uint32_t)got);
        /* The headers the ELF header names must be inside what was read. */
        uint32_t phoff = le32(head + 28);
        uint16_t phentsize = le16(head + 42);
        uint16_t phnum = le16(head + 44);
        ok = got >= 52 && phoff + (uint32_t)phnum * phentsize <= (uint32_t)got;
    }
    (void)k_page_release(pa);
    return ok && size >= 52u;
}

bool k_elf_check_file(k_elf_read_fn read, void *rctx, uint32_t size, k_elf_info *info)
{
    static uint8_t head[K_PAGE];
    if (!read_headers(read, rctx, size, head)) {
        return false;
    }
    return k_elf_check(head, size, info);
}

bool k_elf_load_file(k_elf_read_fn read, void *rctx, uint32_t size, k_elf_segment_fn segment,
                     void *ctx, k_elf_info *info)
{
    static uint8_t head[K_PAGE];
    if (!read_headers(read, rctx, size, head) || !k_elf_check(head, size, info)) {
        return false;
    }
    return load_segments(head, read, segment, ctx);
}
