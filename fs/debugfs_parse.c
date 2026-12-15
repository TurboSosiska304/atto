/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/debugfs.h>

#include <stdbool.h>
#include <stddef.h>

static bool name_eq(const char *name, size_t length, const char *literal) {
  size_t index = 0;

  while (literal[index] != '\0') {
    if (index >= length || name[index] != literal[index]) {
      return false;
    }
    index++;
  }
  return index == length;
}

int debugfs_lookup_kind(enum debugfs_kind dir_kind, const char *name,
                        size_t length) {
  if (name == NULL) {
    return -1;
  }

  switch (dir_kind) {
  case DEBUGFS_ROOT:
    if (name_eq(name, length, "memory")) {
      return DEBUGFS_MEMORY_DIR;
    }
    if (name_eq(name, length, "scheduler")) {
      return DEBUGFS_SCHEDULER_DIR;
    }
    if (name_eq(name, length, "block")) {
      return DEBUGFS_BLOCK_DIR;
    }
    if (name_eq(name, length, "network")) {
      return DEBUGFS_NETWORK_DIR;
    }
    if (name_eq(name, length, "modules")) {
      return DEBUGFS_MODULES_DIR;
    }
    if (name_eq(name, length, "page-cache")) {
      return DEBUGFS_PAGE_CACHE_DIR;
    }
    if (name_eq(name, length, "locks")) {
      return DEBUGFS_LOCKS_DIR;
    }
    if (name_eq(name, length, "trace")) {
      return DEBUGFS_TRACE_DIR;
    }
    if (name_eq(name, length, "fault")) {
      return DEBUGFS_FAULT_DIR;
    }
    return -1;
  case DEBUGFS_MEMORY_DIR:
    if (name_eq(name, length, "free")) {
      return DEBUGFS_MEMORY_FREE;
    }
    if (name_eq(name, length, "total")) {
      return DEBUGFS_MEMORY_TOTAL;
    }
    return -1;
  case DEBUGFS_SCHEDULER_DIR:
    if (name_eq(name, length, "tasks")) {
      return DEBUGFS_SCHED_TASKS;
    }
    return -1;
  case DEBUGFS_BLOCK_DIR:
    if (name_eq(name, length, "devices")) {
      return DEBUGFS_BLOCK_DEVICES;
    }
    return -1;
  case DEBUGFS_NETWORK_DIR:
    if (name_eq(name, length, "devices")) {
      return DEBUGFS_NETWORK_DEVICES;
    }
    return -1;
  case DEBUGFS_MODULES_DIR:
    if (name_eq(name, length, "list")) {
      return DEBUGFS_MODULES_LIST;
    }
    return -1;
  case DEBUGFS_PAGE_CACHE_DIR:
    if (name_eq(name, length, "stats")) {
      return DEBUGFS_PAGE_CACHE_STATS;
    }
    return -1;
  case DEBUGFS_LOCKS_DIR:
    if (name_eq(name, length, "state")) {
      return DEBUGFS_LOCKS_STATE;
    }
    return -1;
  case DEBUGFS_TRACE_DIR:
    if (name_eq(name, length, "events")) {
      return DEBUGFS_TRACE_EVENTS;
    }
    return -1;
  case DEBUGFS_FAULT_DIR:
    if (name_eq(name, length, "inject")) {
      return DEBUGFS_FAULT_STATUS;
    }
    return -1;
  default:
    return -1;
  }
}
