/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * Pipes (see k_pipe.h). The ring: head is where the next byte goes in,
 * tail where the next comes out, count how many are in; each index wraps
 * at K_PIPE_BYTES.
 */

#include <lib/string.h>

#include <kernel/unix/k_pipe.h>

struct k_pipe {
    bool used;
    uint32_t head;
    uint32_t tail;
    uint32_t count;
    uint8_t bytes[K_PIPE_BYTES];
};

static struct k_pipe s_pipes[K_PIPE_MAX];

static struct k_pipe *pipe_of(const k_vnode *v)
{
    return (struct k_pipe *)v->fs_data;
}

static int pipe_read(const k_vnode *file, uint32_t pos, uint8_t *buf, uint32_t n)
{
    (void)pos;
    struct k_pipe *p = pipe_of(file);
    if (p == NULL || p->count == 0u) {
        return -1;   /* nothing to read: would block */
    }
    uint32_t take = n < p->count ? n : p->count;
    for (uint32_t i = 0; i < take; i++) {
        buf[i] = p->bytes[p->tail];
        p->tail = (p->tail + 1u) % K_PIPE_BYTES;
    }
    p->count -= take;
    return (int)take;
}

static int pipe_write(k_vnode *file, uint32_t pos, const uint8_t *buf, uint32_t n)
{
    (void)pos;
    struct k_pipe *p = pipe_of(file);
    if (p == NULL || n > K_PIPE_BYTES - p->count) {
        return -1;   /* no room for all of it: would block */
    }
    for (uint32_t i = 0; i < n; i++) {
        p->bytes[p->head] = buf[i];
        p->head = (p->head + 1u) % K_PIPE_BYTES;
    }
    p->count += n;
    return (int)n;
}

bool k_pipe_create(k_vnode *rd, k_vnode *wr)
{
    struct k_pipe *p = NULL;
    for (uint32_t i = 0; i < K_PIPE_MAX; i++) {
        if (!s_pipes[i].used) {
            p = &s_pipes[i];
            break;
        }
    }
    if (p == NULL) {
        return false;
    }
    p->used = true;
    p->head = 0u;
    p->tail = 0u;
    p->count = 0u;
    memset(p->bytes, 0, sizeof(p->bytes));
    rd->kind = K_VNODE_FILE;
    rd->name = "pipe-in";
    rd->dev = NULL;
    rd->data = NULL;
    rd->fs_data = p;
    rd->size = 0u;
    rd->readdir = NULL;
    rd->read = pipe_read;
    rd->write = NULL;
    wr->kind = K_VNODE_FILE;
    wr->name = "pipe-out";
    wr->dev = NULL;
    wr->data = NULL;
    wr->fs_data = p;
    wr->size = 0u;
    wr->readdir = NULL;
    wr->read = NULL;
    wr->write = pipe_write;
    return true;
}
