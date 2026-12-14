/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/**
 * Queue a function to run on the kernel worker thread.
 *
 * The item is allocated by the workqueue and freed after the callback runs.
 * Callbacks run with interrupts enabled and may block; they must not assume
 * any ordering relative to other items.
 *
 * \returns false when the queue is not initialised or memory is exhausted
 */
bool workqueue_queue(void (*fn)(void *arg), void *arg);

/** Queue one item and wait for it; used by the boot-time self test. */
bool workqueue_selftest(void);

/** Start the worker thread. Called once after the scheduler is ready. */
bool workqueue_init(void);

/** Items waiting or running. */
size_t workqueue_pending(void);

/** Items completed since boot. */
uint64_t workqueue_processed(void);
