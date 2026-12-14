/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#pragma once

#include <atto/cpu.h>

#include <stdbool.h>
#include <stdint.h>

struct spinlock;
void lockdep_lock(struct spinlock *lock);
void lockdep_unlock(struct spinlock *lock);

struct spinlock {
  volatile uint32_t value;
  const char *name;
  uint64_t acquisitions;
  uint64_t contentions;
};

#define SPINLOCK_INIT(lock_name) {0, (lock_name), 0, 0}

static inline void spinlock_init(struct spinlock *lock, const char *name) {
  lock->value = 0;
  lock->name = name;
  lock->acquisitions = 0;
  lock->contentions = 0;
}

static inline void spin_lock(struct spinlock *lock) {
  for (;;) {
    if (__atomic_test_and_set(&lock->value, __ATOMIC_ACQUIRE) == false) {
      __atomic_fetch_add(&lock->acquisitions, 1, __ATOMIC_RELAXED);
#ifdef CONFIG_ATTO_LOCKDEP
      lockdep_lock(lock);
#endif
      return;
    }
    __atomic_fetch_add(&lock->contentions, 1, __ATOMIC_RELAXED);
    while (__atomic_load_n(&lock->value, __ATOMIC_RELAXED) != 0)
      cpu_relax();
  }
}

static inline void spin_unlock(struct spinlock *lock) {
#ifdef CONFIG_ATTO_LOCKDEP
  lockdep_unlock(lock);
#endif
  __atomic_clear(&lock->value, __ATOMIC_RELEASE);
}

static inline uint64_t spin_lock_irqsave(struct spinlock *lock) {
  uint64_t flags = cpu_save_flags();

  cpu_disable_interrupts();
  spin_lock(lock);
  return flags;
}

static inline void spin_unlock_irqrestore(struct spinlock *lock,
                                          uint64_t flags) {
  spin_unlock(lock);
  cpu_restore_flags(flags);
}
