/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum trace_kind {
  TRACE_SYSCALL = 0,
  TRACE_PAGE_CACHE,
  TRACE_SCHED,
  TRACE_BLOCK_IO,
  TRACE_KIND_COUNT
};

#ifdef CONFIG_ATTO_TRACE

void trace_init(void);
void trace_point(enum trace_kind kind, uint32_t id, uint64_t arg0,
                 uint64_t arg1);
uint64_t trace_count(enum trace_kind kind);
size_t trace_dump(char *buf, size_t size);
bool trace_selftest(void);

#else

static inline void trace_init(void) {
}
static inline void trace_point(enum trace_kind kind, uint32_t id, uint64_t arg0,
                               uint64_t arg1) {
  (void)kind;
  (void)id;
  (void)arg0;
  (void)arg1;
}
static inline uint64_t trace_count(enum trace_kind kind) {
  (void)kind;
  return 0;
}
static inline size_t trace_dump(char *buf, size_t size) {
  if (buf != NULL && size > 0) {
    buf[0] = '\0';
  }
  return 0;
}
static inline bool trace_selftest(void) {
  return true;
}

#endif
