/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * Implementation notes are next to the code they explain. The one
 * subtlety a reader should take away: a task that blocks is removed from
 * the ready list and put on exactly one object's wait list; the object's
 * give path moves it back. A deadline moves it back with a timeout result.
 */

#include <inttypes.h>

#include <hal/hal.h>
#include <kernel/rtos/k_config.h>
#include <kernel/rtos/k_sched.h>
#include <kernel/rtos/k_sync.h>

static void mutex_recompute_inheritance(k_mutex *m);

/* -- wait lists ------------------------------------------------------------ */

/* Insert before the first waiter of lower priority: highest priority first,
 * FIFO among equals. */
static void wait_insert(k_task **head, k_task *t)
{
    k_task **pp = head;
    while (*pp != NULL && (*pp)->prio <= t->prio) {
        pp = &(*pp)->wait_next;
    }
    t->wait_next = *pp;
    *pp = t;
}

static void wait_remove(k_task **head, k_task *t)
{
    k_task **pp = head;
    while (*pp != NULL) {
        if (*pp == t) {
            *pp = t->wait_next;
            t->wait_next = NULL;
            return;
        }
        pp = &(*pp)->wait_next;
    }
}

/* Removes the first waiter and makes it ready with an OK result. */
static void wait_wake_one(k_task **head)
{
    k_task *t = *head;
    if (t == NULL) {
        return;
    }
    *head = t->wait_next;
    t->wait_next = NULL;
    t->wait_obj = NULL;
    t->wait_kind = K_WAIT_NONE;
    t->wait_result = K_WAIT_OK;
    k_sched_wake(t);
}

/* Blocks the current task on `*head`. Caller holds a critical section and
 * keeps holding it across the switch: the scheduler runs with interrupts
 * masked until the next task restores its own state. */
static void block_on(k_task **head, void *obj, k_wait_kind kind, uint32_t timeout)
{
    if (hal_in_isr()) {
        hal_panic("blocking call (kind %u) from ISR context", (unsigned)kind);
    }
    k_task *t = k_cur;
    t->wait_obj = obj;
    t->wait_kind = kind;
    t->wait_result = K_WAIT_OK;
    t->wait_timed = (timeout != K_WAIT_FOREVER);
    if (t->wait_timed) {
        t->wake_tick = k_sched_ticks() + timeout;
    }
    t->state = K_BLOCKED;
    k_sched_remove(t);
    wait_insert(head, t);
    hal_context_switch();
}

/* Ticks left of a timeout that started at `start`; 0 once it has passed. */
static uint32_t remaining(uint32_t timeout, uint32_t start)
{
    if (timeout == K_WAIT_FOREVER) {
        return K_WAIT_FOREVER;
    }
    uint32_t elapsed = k_sched_ticks() - start;
    return (elapsed >= timeout) ? 0 : timeout - elapsed;
}

/* Deadline handling for every object kind. The tick calls this with
 * interrupts masked. */
void k_wait_timeout(k_task *t)
{
    switch (t->wait_kind) {
    case K_WAIT_SEM: {
        k_sem *s = t->wait_obj;
        wait_remove(&s->waiters, t);
        break;
    }
    case K_WAIT_MUTEX: {
        k_mutex *m = t->wait_obj;
        wait_remove(&m->waiters, t);
        mutex_recompute_inheritance(m);
        break;
    }
    case K_WAIT_QUEUE_SEND: {
        k_queue *q = t->wait_obj;
        wait_remove(&q->send_waiters, t);
        break;
    }
    case K_WAIT_QUEUE_RECV: {
        k_queue *q = t->wait_obj;
        wait_remove(&q->recv_waiters, t);
        break;
    }
    case K_WAIT_EVENT: {
        k_event *e = t->wait_obj;
        wait_remove(&e->waiters, t);
        t->wait_flags = 0;
        break;
    }
    case K_WAIT_POOL: {
        k_mempool *p = t->wait_obj;
        wait_remove(&p->waiters, t);
        break;
    }
    default:
        hal_panic("k_wait_timeout: task %s is not waiting", t->name ? t->name : "?");
    }
    t->wait_obj = NULL;
    t->wait_kind = K_WAIT_NONE;
    t->wait_result = K_WAIT_TIMED_OUT;
    k_sched_wake(t);
}

/* -- semaphore --------------------------------------------------------------- */

void k_sem_init(k_sem *s, uint32_t initial, uint32_t limit)
{
    if (limit == 0 || initial > limit) {
        hal_panic("k_sem_init: initial %" PRIu32 " > limit %" PRIu32, initial, limit);
    }
    s->count = initial;
    s->limit = limit;
    s->waiters = NULL;
}

bool k_sem_take(k_sem *s, uint32_t timeout)
{
    uint32_t start = k_sched_ticks();
    for (;;) {
        uint32_t left = remaining(timeout, start);
        bool crit = hal_critical_enter();
        if (s->count > 0) {
            s->count--;
            hal_critical_exit(crit);
            return true;
        }
        if (left == 0) {
            hal_critical_exit(crit);
            return false;
        }
        block_on(&s->waiters, s, K_WAIT_SEM, left);
        hal_critical_exit(crit);

        /* A give hands the semaphore to the waiter without touching count,
         * so a wake is final: either we hold it or the deadline passed. */
        return k_cur->wait_result == K_WAIT_OK;
    }
}

void k_sem_give(k_sem *s)
{
    bool crit = hal_critical_enter();
    if (s->waiters != NULL) {
        wait_wake_one(&s->waiters);
    } else if (s->count < s->limit) {
        s->count++;
    } else {
        hal_critical_exit(crit);
        hal_panic("k_sem_give: count %" PRIu32 " already at limit %" PRIu32, s->count, s->limit);
    }
    hal_critical_exit(crit);
}

uint32_t k_sem_count(const k_sem *s)
{
    return s->count;
}

/* -- mutex -------------------------------------------------------------------- */

/* The owner runs at the highest priority among itself and its waiters. */
static void mutex_recompute_inheritance(k_mutex *m)
{
    k_task *owner = m->owner;
    if (owner == NULL) {
        return;
    }
    uint8_t p = owner->base_prio;
    for (k_task *w = m->waiters; w != NULL; w = w->wait_next) {
        if (w->prio < p) {
            p = w->prio;
        }
    }
    k_sched_reprioritize(owner, p);
}

void k_mutex_init(k_mutex *m)
{
    m->owner = NULL;
    m->waiters = NULL;
}

bool k_mutex_lock(k_mutex *m, uint32_t timeout)
{
    uint32_t start = k_sched_ticks();
    for (;;) {
        uint32_t left = remaining(timeout, start);
        bool crit = hal_critical_enter();
        if (m->owner == NULL) {
            m->owner = k_cur;
            hal_critical_exit(crit);
            return true;
        }
        if (m->owner == k_cur) {
            hal_critical_exit(crit);
            hal_panic("k_mutex_lock: task %s already holds the mutex", k_cur->name);
        }
        if (left == 0) {
            hal_critical_exit(crit);
            return false;
        }
        /* Priority inheritance: raise the owner to our priority before we
         * stop being runnable, so it finishes its critical section before
         * anything between our two priorities pre-empts it. */
        if (k_cur->prio < m->owner->prio) {
            k_sched_reprioritize(m->owner, k_cur->prio);
        }
        block_on(&m->waiters, m, K_WAIT_MUTEX, left);
        hal_critical_exit(crit);

        /* Unlock hands ownership to the first waiter before waking it, so a
         * wake with OK means the mutex is ours. */
        return k_cur->wait_result == K_WAIT_OK;
    }
}

bool k_mutex_unlock(k_mutex *m)
{
    bool crit = hal_critical_enter();
    if (m->owner != k_cur) {
        hal_critical_exit(crit);
        return false;
    }
    if (m->waiters == NULL) {
        m->owner = NULL;
    } else {
        m->owner = m->waiters;
        wait_wake_one(&m->waiters);
    }
    /* Drop any inherited priority before anything else can run. */
    k_sched_reprioritize(k_cur, k_cur->base_prio);
    mutex_recompute_inheritance(m);
    hal_critical_exit(crit);
    return true;
}

bool k_mutex_locked_by_current(const k_mutex *m)
{
    return m->owner == k_cur;
}

/* -- queue -------------------------------------------------------------------- */

void k_queue_init(k_queue *q, void **slots, size_t cap)
{
    if (slots == NULL || cap == 0) {
        hal_panic("k_queue_init: no storage");
    }
    q->slots = slots;
    q->cap = cap;
    q->head = 0;
    q->count = 0;
    q->recv_waiters = NULL;
    q->send_waiters = NULL;
}

bool k_queue_send(k_queue *q, void *item, uint32_t timeout)
{
    uint32_t start = k_sched_ticks();
    for (;;) {
        uint32_t left = remaining(timeout, start);
        bool crit = hal_critical_enter();
        if (q->count < q->cap) {
            q->slots[(q->head + q->count) % q->cap] = item;
            q->count++;
            wait_wake_one(&q->recv_waiters);
            hal_critical_exit(crit);
            return true;
        }
        if (left == 0 || hal_in_isr()) {
            hal_critical_exit(crit);
            return false;
        }
        block_on(&q->send_waiters, q, K_WAIT_QUEUE_SEND, left);
        hal_critical_exit(crit);
        /* A receiver woke us because a slot opened; re-check, since a
         * higher-priority sender may have filled it first. */
    }
}

bool k_queue_recv(k_queue *q, void **item, uint32_t timeout)
{
    uint32_t start = k_sched_ticks();
    for (;;) {
        uint32_t left = remaining(timeout, start);
        bool crit = hal_critical_enter();
        if (q->count > 0) {
            if (item != NULL) {
                *item = q->slots[q->head];
            }
            q->head = (q->head + 1) % q->cap;
            q->count--;
            wait_wake_one(&q->send_waiters);
            hal_critical_exit(crit);
            return true;
        }
        if (left == 0) {
            hal_critical_exit(crit);
            return false;
        }
        block_on(&q->recv_waiters, q, K_WAIT_QUEUE_RECV, left);
        hal_critical_exit(crit);
        if (k_cur->wait_result != K_WAIT_OK) {
            return false;
        }
        /* A sender woke us; re-check in case the item was taken first. */
    }
}

size_t k_queue_count(const k_queue *q)
{
    return q->count;
}

/* -- event group ---------------------------------------------------------------- */

static bool event_satisfied(const k_event *e, const k_task *t)
{
    uint32_t hit = e->flags & t->wait_flags;
    return t->wait_all ? (hit == t->wait_flags) : (hit != 0);
}

void k_event_init(k_event *e)
{
    e->flags = 0;
    e->waiters = NULL;
}

/* Completes `t`'s wait. The consumed bits are cleared here, before the
 * waiter can run, so a second task waiting for the same bits with
 * clear_on_exit is not released by the same event. */
static void event_release(k_event *e, k_task *t)
{
    uint32_t got = e->flags & t->wait_flags;
    if (t->wait_clear) {
        e->flags &= ~got;
    }
    wait_remove(&e->waiters, t);
    t->wait_obj = NULL;
    t->wait_kind = K_WAIT_NONE;
    t->wait_result = K_WAIT_OK;
    t->wait_flags = got;
    k_sched_wake(t);
}

void k_event_set(k_event *e, uint32_t flags)
{
    flags &= K_EVENT_ALL_MASK;
    if (flags == 0) {
        return;
    }
    bool crit = hal_critical_enter();
    e->flags |= flags;
    /* Walk a snapshot of the list because event_release unlinks entries. */
    k_task *t = e->waiters;
    while (t != NULL) {
        k_task *next = t->wait_next;
        if (event_satisfied(e, t)) {
            event_release(e, t);
        }
        t = next;
    }
    hal_critical_exit(crit);
}

void k_event_clear(k_event *e, uint32_t flags)
{
    bool crit = hal_critical_enter();
    e->flags &= ~flags;
    hal_critical_exit(crit);
}

uint32_t k_event_wait(k_event *e, uint32_t flags, bool all, bool clear_on_exit, uint32_t timeout)
{
    flags &= K_EVENT_ALL_MASK;
    if (flags == 0) {
        hal_panic("k_event_wait: no bits requested");
    }
    uint32_t start = k_sched_ticks();
    for (;;) {
        uint32_t left = remaining(timeout, start);
        bool crit = hal_critical_enter();
        uint32_t hit = e->flags & flags;
        if (all ? (hit == flags) : (hit != 0)) {
            if (clear_on_exit) {
                e->flags &= ~hit;
            }
            hal_critical_exit(crit);
            return hit;
        }
        if (left == 0) {
            hal_critical_exit(crit);
            return 0;
        }
        k_cur->wait_flags = flags;
        k_cur->wait_all = all;
        k_cur->wait_clear = clear_on_exit;
        block_on(&e->waiters, e, K_WAIT_EVENT, left);
        hal_critical_exit(crit);

        /* A release records the bits before waking us, so the wait is final:
         * wait_flags holds the answer or the deadline passed. */
        return k_cur->wait_result == K_WAIT_OK ? k_cur->wait_flags : 0;
    }
}

uint32_t k_event_get(const k_event *e)
{
    return e->flags;
}

/* -- memory pool ----------------------------------------------------------------- */

static bool pool_owns(const k_mempool *p, const void *block)
{
    uintptr_t b = (uintptr_t)block;
    uintptr_t s = (uintptr_t)p->storage;
    return b >= s && b < s + p->blocks * p->block_size && (b - s) % p->block_size == 0;
}

void k_mempool_init(k_mempool *p, void *storage, size_t block_size, size_t blocks)
{
    if (storage == NULL || blocks == 0) {
        hal_panic("k_mempool_init: no storage");
    }
    /* A free block holds the next pointer in its first word. */
    if (block_size < sizeof(void *) || block_size % sizeof(void *) != 0 ||
        (uintptr_t)storage % sizeof(void *) != 0) {
        hal_panic("k_mempool_init: block size or storage alignment invalid");
    }
    p->free_list = NULL;
    p->storage = storage;
    p->block_size = block_size;
    p->blocks = blocks;
    p->free_count = 0;
    p->waiters = NULL;
    /* Push from the end so the first alloc returns the first block. */
    for (size_t i = blocks; i > 0; i--) {
        k_mempool_free(p, (uint8_t *)storage + (i - 1) * block_size);
    }
}

void *k_mempool_alloc(k_mempool *p, uint32_t timeout)
{
    uint32_t start = k_sched_ticks();
    for (;;) {
        uint32_t left = remaining(timeout, start);
        bool crit = hal_critical_enter();
        if (p->free_list != NULL) {
            void *b = p->free_list;
            p->free_list = *(void **)b;
            p->free_count--;
            hal_critical_exit(crit);
            return b;
        }
        if (left == 0 || hal_in_isr()) {
            hal_critical_exit(crit);
            return NULL;
        }
        block_on(&p->waiters, p, K_WAIT_POOL, left);
        hal_critical_exit(crit);
        /* A free woke us; re-check, since a higher-priority task may have
         * taken the block before we ran. */
    }
}

void k_mempool_free(k_mempool *p, void *block)
{
    if (!pool_owns(p, block)) {
        hal_panic("k_mempool_free: block not from this pool");
    }
    bool crit = hal_critical_enter();
    /* A linear scan is fine for the small pools an RTOS uses, and it turns a
     * double free, which silently corrupts a free list elsewhere, into a
     * panic at the guilty call site. */
    for (void *f = p->free_list; f != NULL; f = *(void **)f) {
        if (f == block) {
            hal_critical_exit(crit);
            hal_panic("k_mempool_free: double free");
        }
    }
    *(void **)block = p->free_list;
    p->free_list = block;
    p->free_count++;
    wait_wake_one(&p->waiters);
    hal_critical_exit(crit);
}

size_t k_mempool_available(const k_mempool *p)
{
    return p->free_count;
}
