/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

struct spinlock;

#ifdef CONFIG_ATTO_LOCKDEP

void lockdep_init(void);
void lockdep_lock(struct spinlock *lock);
void lockdep_unlock(struct spinlock *lock);
bool lockdep_selftest(void);
uint64_t lockdep_errors(void);

#else

static inline void lockdep_init(void) {
}
static inline void lockdep_lock(struct spinlock *lock) {
  (void)lock;
}
static inline void lockdep_unlock(struct spinlock *lock) {
  (void)lock;
}
static inline bool lockdep_selftest(void) {
  return true;
}
static inline uint64_t lockdep_errors(void) {
  return 0;
}

#endif
