/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/debugfs.h>

#include "test.h"

#include <string.h>

static int lookup(enum debugfs_kind dir, const char *name) {
  return debugfs_lookup_kind(dir, name, strlen(name));
}

void test_debugfs_root_lookup(void) {
  TEST_ASSERT_EQ_INT(DEBUGFS_MEMORY_DIR, lookup(DEBUGFS_ROOT, "memory"));
  TEST_ASSERT_EQ_INT(DEBUGFS_SCHEDULER_DIR, lookup(DEBUGFS_ROOT, "scheduler"));
  TEST_ASSERT_EQ_INT(DEBUGFS_BLOCK_DIR, lookup(DEBUGFS_ROOT, "block"));
  TEST_ASSERT_EQ_INT(DEBUGFS_NETWORK_DIR, lookup(DEBUGFS_ROOT, "network"));
  TEST_ASSERT_EQ_INT(DEBUGFS_MODULES_DIR, lookup(DEBUGFS_ROOT, "modules"));
  TEST_ASSERT_EQ_INT(DEBUGFS_PAGE_CACHE_DIR,
                     lookup(DEBUGFS_ROOT, "page-cache"));
}

void test_debugfs_file_lookup(void) {
  TEST_ASSERT_EQ_INT(DEBUGFS_MEMORY_FREE, lookup(DEBUGFS_MEMORY_DIR, "free"));
  TEST_ASSERT_EQ_INT(DEBUGFS_MEMORY_TOTAL, lookup(DEBUGFS_MEMORY_DIR, "total"));
  TEST_ASSERT_EQ_INT(DEBUGFS_SCHED_TASKS,
                     lookup(DEBUGFS_SCHEDULER_DIR, "tasks"));
  TEST_ASSERT_EQ_INT(DEBUGFS_BLOCK_DEVICES,
                     lookup(DEBUGFS_BLOCK_DIR, "devices"));
  TEST_ASSERT_EQ_INT(DEBUGFS_NETWORK_DEVICES,
                     lookup(DEBUGFS_NETWORK_DIR, "devices"));
  TEST_ASSERT_EQ_INT(DEBUGFS_MODULES_LIST, lookup(DEBUGFS_MODULES_DIR, "list"));
  TEST_ASSERT_EQ_INT(DEBUGFS_PAGE_CACHE_STATS,
                     lookup(DEBUGFS_PAGE_CACHE_DIR, "stats"));
}

void test_debugfs_lookup_rejects_unknown(void) {
  TEST_ASSERT_EQ_INT(-1, lookup(DEBUGFS_ROOT, "nope"));
  TEST_ASSERT_EQ_INT(-1, lookup(DEBUGFS_ROOT, "mem"));
  TEST_ASSERT_EQ_INT(-1, lookup(DEBUGFS_MEMORY_DIR, "tasks"));
  TEST_ASSERT_EQ_INT(-1, lookup(DEBUGFS_PAGE_CACHE_DIR, "stat"));
  TEST_ASSERT_EQ_INT(-1, debugfs_lookup_kind(DEBUGFS_ROOT, "memory", 5));
  TEST_ASSERT_EQ_INT(-1, debugfs_lookup_kind(DEBUGFS_ROOT, NULL, 0));
}
