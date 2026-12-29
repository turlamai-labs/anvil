/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * Pipes (see k_pipe.h). The ring: head is where the next byte goes in,
 * tail where the next comes out, count how many are in; each index wraps
 * at K_PIPE_BYTES.
 *
 * Waiting (Milestone 9). A pipe knows who is on each side: readers and
 * writers count the open descriptions of each end (k_file.c calls
 * opened and closed), and rd_waiters and wr_waiters are a bit per
 * process for the ones blocked in a read or a write on this pipe. So:
 *
 *   read, pipe empty, writers > 0  K_VFS_WOULD_BLOCK: the reader is
 *                                  put in rd_waiters and blocked
 *                                  (k_proc_block); the write that puts
 *                                  bytes in wakes the readers.
 *   read, pipe empty, no writers   0: the end of the file, as in Unix.
 *   write, no room, readers > 0    K_VFS_WOULD_BLOCK: the writer waits
 *                                  for the read that makes room.
 *   write, no readers              -1: a broken pipe.
 *
 * A process that waits is registered on the side it waits for (pipe_wait)
 * and then blocked by the file layer (k_proc_block); it is woken by
 * k_proc_wake and makes its call again (k_proc.h), so this file never
 * keeps a byte aside for a waiter: the next call finds the ring as it
 * is, which is why a wake is just "run again", and why the waiter bits
 * are cleared on a wake: whoever still has nothing registers again.
 * Nothing runs between the read that found nothing and the registration
 * of the waiter (one core, no preemption inside the kernel), so no wake
 * is lost.
 */

#include <hal/hal.h>
#include <lib/string.h>

#include <unix/kernel/k_pipe.h>

#include <unix/kernel/k_proc.h>

struct k_pipe {
    bool used;
    uint32_t head;
    uint32_t tail;
    uint32_t count;
    uint32_t readers;   /* open descriptions of the read end */
    uint32_t writers;   /* open descriptions of the write end */
    uint8_t rd_waiters; /* bit pid: blocked in a read on this pipe */
    uint8_t wr_waiters;
    uint8_t bytes[K_PIPE_BYTES];
};

static struct k_pipe s_pipes[K_PIPE_MAX];

static struct k_pipe *pipe_of(const k_vnode *v)
{
    return (struct k_pipe *)v->fs_data;
}

/* Everyone blocked on one side of the pipe runs again (k_proc_wake); the
 * bits go, since a process that still has nothing puts itself back. */
static void wake_side(uint8_t *waiters)
{
    uint8_t mask = *waiters;
    *waiters = 0u;
    for (k_pid pid = 1; pid < K_MAX_PROCS; pid++) {
        if ((mask & (uint8_t)(1u << pid)) != 0u) {
            k_proc_wake(pid);
        }
    }
}

static int pipe_read(const k_vnode *file, uint32_t pos, uint8_t *buf, uint32_t n)
{
    (void)pos;
    struct k_pipe *p = pipe_of(file);
    if (p == NULL) {
        return -1;
    }
    if (p->count == 0u) {
        return p->writers == 0u ? 0 : K_VFS_WOULD_BLOCK;
    }
    uint32_t take = n < p->count ? n : p->count;
    for (uint32_t i = 0; i < take; i++) {
        buf[i] = p->bytes[p->tail];
        p->tail = (p->tail + 1u) % K_PIPE_BYTES;
    }
    p->count -= take;
    /* Room again: a writer waiting for it runs again. */
    wake_side(&p->wr_waiters);
    return (int)take;
}

static int pipe_write(k_vnode *file, uint32_t pos, const uint8_t *buf, uint32_t n)
{
    (void)pos;
    struct k_pipe *p = pipe_of(file);
    if (p == NULL || n > K_PIPE_BYTES || p->readers == 0u) {
        /* More than the pipe holds would wait forever; nobody reading is
         * a broken pipe, whatever the room: Unix tells the writer with
         * SIGPIPE as well as with -1, and so does this. */
        if (p != NULL && p->readers == 0u) {
            k_proc_signal(k_proc_current(), K_SIG_PIPE);
        }
        return -1;
    }
    if (n > K_PIPE_BYTES - p->count) {
        /* No room for all of it now: wait for a reader. */
        return K_VFS_WOULD_BLOCK;
    }
    for (uint32_t i = 0; i < n; i++) {
        p->bytes[p->head] = buf[i];
        p->head = (p->head + 1u) % K_PIPE_BYTES;
    }
    p->count += n;
    /* Bytes in: a reader waiting for them runs again. */
    wake_side(&p->rd_waiters);
    return (int)n;
}

static void pipe_opened(const k_vnode *v)
{
    struct k_pipe *p = pipe_of(v);
    if (v->write != NULL) {
        p->writers++;
    } else {
        p->readers++;
    }
}

/* A description is gone (closed, or the process that held it exited).
 * With the last writer gone every reader sees the end of the file, with
 * the last reader gone every writer sees a broken pipe: both are what a
 * blocked process is told by being run again. */
static void pipe_closed(const k_vnode *v)
{
    struct k_pipe *p = pipe_of(v);
    if (v->write != NULL) {
        p->writers--;
        if (p->writers == 0u) {
            wake_side(&p->rd_waiters);
        }
    } else {
        p->readers--;
        if (p->readers == 0u) {
            wake_side(&p->wr_waiters);
        }
    }
    if (p->readers == 0u && p->writers == 0u) {
        p->used = false;   /* nobody on either side: the pipe is free again */
    }
}

/* Whether a read or a write would be answered now (k_vfs.h): a read has
 * bytes or is at the end of the file; a write has room or is broken
 * (answered with -1). */
static int pipe_ready(const k_vnode *v, uint32_t pos, bool write)
{
    (void)pos;
    struct k_pipe *p = pipe_of(v);
    if (write) {
        return p->readers == 0u || p->count < K_PIPE_BYTES ? 1 : 0;
    }
    return p->count != 0u || p->writers == 0u ? 1 : 0;
}

/* The process is about to block on this side of the pipe (k_proc_block
 * follows in the caller): put it among those woken when the side is
 * ready. Nothing runs between a read that found nothing and this, so
 * no wake is lost. */
static void pipe_wait(const k_vnode *v, bool write)
{
    struct k_pipe *p = pipe_of(v);
    k_pid pid = k_proc_current();
    k_printf("[unix  ] proc %u: pipe %s waits\n", pid, write ? "write" : "read");
    if (write) {
        p->wr_waiters |= (uint8_t)(1u << pid);
    } else {
        p->rd_waiters |= (uint8_t)(1u << pid);
    }
}

static void end_init(k_vnode *v, const char *name, struct k_pipe *p)
{
    k_vnode_init(v, name);
    v->kind = K_VNODE_FILE;
    v->fs_data = p;
    v->stream = true;
    v->opened = pipe_opened;
    v->closed = pipe_closed;
    v->ready = pipe_ready;
    v->wait = pipe_wait;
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
    p->readers = 0u;
    p->writers = 0u;
    p->rd_waiters = 0u;
    p->wr_waiters = 0u;
    memset(p->bytes, 0, sizeof(p->bytes));
    /* The two ends are the same pipe to the file layer: it tells each
     * end's hooks (opened, closed) when a description comes and goes. */
    end_init(rd, "pipe-in", p);
    rd->read = pipe_read;
    end_init(wr, "pipe-out", p);
    wr->write = pipe_write;
    return true;
}
