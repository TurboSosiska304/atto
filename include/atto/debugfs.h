/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#pragma once

#include <stdbool.h>
#include <stddef.h>

enum debugfs_kind {
  DEBUGFS_ROOT = 0,
  DEBUGFS_MEMORY_DIR,
  DEBUGFS_SCHEDULER_DIR,
  DEBUGFS_BLOCK_DIR,
  DEBUGFS_NETWORK_DIR,
  DEBUGFS_MODULES_DIR,
  DEBUGFS_PAGE_CACHE_DIR,
  DEBUGFS_LOCKS_DIR,
  DEBUGFS_TRACE_DIR,
  DEBUGFS_FAULT_DIR,
  DEBUGFS_MEMORY_FREE,
  DEBUGFS_MEMORY_TOTAL,
  DEBUGFS_SCHED_TASKS,
  DEBUGFS_BLOCK_DEVICES,
  DEBUGFS_NETWORK_DEVICES,
  DEBUGFS_MODULES_LIST,
  DEBUGFS_PAGE_CACHE_STATS,
  DEBUGFS_LOCKS_STATE,
  DEBUGFS_TRACE_EVENTS,
  DEBUGFS_FAULT_STATUS,
};

/**
 * Mount a generated debugfs at \p path.
 *
 * The mount exposes read-only kernel state for inspection: memory, scheduler,
 * block, network, module and page-cache information. It is mounted once.
 */
bool debugfs_mount(const char *path);

/**
 * Resolve a child name inside a debugfs directory.
 *
 * \returns the child kind, or -1 when \p name is not a known entry.
 */
int debugfs_lookup_kind(enum debugfs_kind dir_kind, const char *name,
                        size_t length);
