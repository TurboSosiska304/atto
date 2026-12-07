/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#pragma once

#include <atto/spinlock.h>

#include <stdbool.h>
#include <stdint.h>

struct task;

struct wait_queue {
  struct spinlock lock;
  struct task *head;
  struct task *tail;
};

void wait_queue_init(struct wait_queue *queue, const char *name);
void wait_queue_wake_one(struct wait_queue *queue);
void wait_queue_wake_all(struct wait_queue *queue);
bool wait_queue_empty(struct wait_queue *queue);

/*
 * Sleeps until woken, deadline reached, or (if interruptible) a signal is
 * pending. deadline_ticks == 0 means no timeout. Returns 0 on wake, -ETIMEDOUT
 * on timeout, or -EINTR on interrupt.
 */
int wait_queue_wait(struct wait_queue *queue, bool interruptible,
                    uint64_t deadline_ticks);
