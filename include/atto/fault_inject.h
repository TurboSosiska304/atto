/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum fault_inject_point {
  FAULT_INJECT_KMALLOC = 0,
  FAULT_INJECT_PHYS,
  FAULT_INJECT_PAGE_CACHE,
  FAULT_INJECT_VFS,
  FAULT_INJECT_COUNT
};

#ifdef CONFIG_ATTO_FAULT_INJECT

void fault_inject_init(void);
void fault_inject_set(enum fault_inject_point point, uint32_t countdown,
                      uint32_t hits);
bool fault_inject_should_fail(enum fault_inject_point point);
uint64_t fault_inject_hits(enum fault_inject_point point);
void fault_inject_clear(enum fault_inject_point point);
size_t fault_inject_dump(char *buf, size_t size);
bool fault_inject_selftest(void);

#else

static inline void fault_inject_init(void) {
}
static inline void fault_inject_set(enum fault_inject_point point,
                                    uint32_t countdown, uint32_t hits) {
  (void)point;
  (void)countdown;
  (void)hits;
}
static inline bool fault_inject_should_fail(enum fault_inject_point point) {
  (void)point;
  return false;
}
static inline uint64_t fault_inject_hits(enum fault_inject_point point) {
  (void)point;
  return 0;
}
static inline void fault_inject_clear(enum fault_inject_point point) {
  (void)point;
}
static inline size_t fault_inject_dump(char *buf, size_t size) {
  const char *msg = "point countdown remaining hits checks\n"
                    "kmalloc 0 0 0 0\n"
                    "phys 0 0 0 0\n"
                    "page_cache 0 0 0 0\n"
                    "vfs 0 0 0 0\n";
  size_t i = 0;
  if (buf == NULL || size == 0) {
    return 0;
  }
  while (msg[i] != '\0' && i + 1 < size) {
    buf[i] = msg[i];
    i++;
  }
  buf[i] = '\0';
  return i;
}
static inline bool fault_inject_selftest(void) {
  return true;
}

#endif
