/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * Event group: a word of bits that tasks wait on.
 *
 * A waiter asks for all or any of a set of bits. One set can release
 * several tasks. With clear_on_exit the bits that satisfied the wait are
 * cleared before the waiter resumes, so an event is consumed by exactly
 * one task even when several wait for the same bits. That is the
 * difference between an event and a flag: an event is consumed.
 */

#pragma once

#include <stdbool.h>
#include <stdint.h>

#include <rtos/kernel/k_task.h>

/* Bits 0..23 are valid. */
#define K_EVENT_ALL_MASK 0x00FFFFFFu

typedef struct k_event {
    uint32_t flags;
    struct k_task *waiters;
} k_event;

void k_event_init(k_event *e);

/* Sets bits and wakes every waiter whose condition they complete. Safe from
 * tasks and ISRs. */
void k_event_set(k_event *e, uint32_t flags);

/* Clears bits. Safe from tasks and ISRs. */
void k_event_clear(k_event *e, uint32_t flags);

/* Waits until every (all) or any of `flags` is set, up to `timeout` ticks.
 * Returns the bits that satisfied the wait, or 0 on timeout. Must not be
 * called from an ISR. */
uint32_t k_event_wait(k_event *e, uint32_t flags, bool all, bool clear_on_exit, uint32_t timeout);

uint32_t k_event_get(const k_event *e);
