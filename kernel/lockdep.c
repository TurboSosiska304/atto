/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/cpu.h>
#include <atto/lockdep.h>
#include <atto/printk.h>
#include <atto/smp.h>
#include <atto/spinlock.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef CONFIG_ATTO_LOCKDEP

#define LOCKDEP_MAX_HELD 8
#define LOCKDEP_MAX_CLASSES 32
#define LOCKDEP_MAX_CPUS 16

struct lockdep_cpu {
  const struct spinlock *held[LOCKDEP_MAX_HELD];
  size_t depth;
};

static struct lockdep_cpu cpu_state[LOCKDEP_MAX_CPUS];
static const struct spinlock *classes[LOCKDEP_MAX_CLASSES];
static uint8_t order[LOCKDEP_MAX_CLASSES][LOCKDEP_MAX_CLASSES];
static size_t class_count;
static volatile uint32_t lockdep_gate;
static uint64_t lockdep_errors_count;
static bool lockdep_ready;

static void gate_lock(void) {
  while (__atomic_test_and_set(&lockdep_gate, __ATOMIC_ACQUIRE)) {
    cpu_relax();
  }
}

static void gate_unlock(void) {
  __atomic_clear(&lockdep_gate, __ATOMIC_RELEASE);
}

static int class_index(const struct spinlock *lock) {
  for (size_t i = 0; i < class_count; i++) {
    if (classes[i] == lock) {
      return (int)i;
    }
  }
  if (class_count < LOCKDEP_MAX_CLASSES) {
    classes[class_count] = lock;
    return (int)class_count++;
  }
  return -1;
}

static void lockdep_report(const char *msg, const struct spinlock *lock) {
  lockdep_errors_count++;
  printk("atto: lockdep: %s lock=%s(%p) errors=%lu\n", msg,
         (lock != NULL && lock->name != NULL) ? lock->name : "?",
         (const void *)lock, (unsigned long)lockdep_errors_count);
}

void lockdep_init(void) {
  gate_lock();
  for (size_t i = 0; i < LOCKDEP_MAX_CPUS; i++) {
    cpu_state[i].depth = 0;
    for (size_t j = 0; j < LOCKDEP_MAX_HELD; j++) {
      cpu_state[i].held[j] = NULL;
    }
  }
  for (size_t i = 0; i < LOCKDEP_MAX_CLASSES; i++) {
    classes[i] = NULL;
    for (size_t j = 0; j < LOCKDEP_MAX_CLASSES; j++) {
      order[i][j] = 0;
    }
  }
  class_count = 0;
  lockdep_errors_count = 0;
  lockdep_ready = true;
  gate_unlock();
  printk("atto: lockdep enabled\n");
}

uint64_t lockdep_errors(void) {
  uint64_t v;

  gate_lock();
  v = lockdep_errors_count;
  gate_unlock();
  return v;
}

void lockdep_lock(struct spinlock *lock) {
  uint32_t cpu;
  struct lockdep_cpu *st;
  int idx;

  if (!lockdep_ready || lock == NULL) {
    return;
  }
  {
    struct cpu_local *c = cpu_local();
    cpu = c != NULL ? c->cpu_index : 0;
  }
  if (cpu >= LOCKDEP_MAX_CPUS) {
    return;
  }
  gate_lock();
  st = &cpu_state[cpu];
  for (size_t i = 0; i < st->depth; i++) {
    if (st->held[i] == lock) {
      lockdep_report("double-lock", lock);
      gate_unlock();
      return;
    }
  }
  idx = class_index(lock);
  if (idx >= 0) {
    for (size_t i = 0; i < st->depth; i++) {
      int prev = class_index(st->held[i]);
      if (prev < 0) {
        continue;
      }
      if (order[idx][prev] != 0) {
        lockdep_report("lock-order-inversion", lock);
      }
      order[prev][idx] = 1;
    }
  }
  if (st->depth < LOCKDEP_MAX_HELD) {
    st->held[st->depth++] = lock;
  } else {
    lockdep_report("held-lock-stack-overflow", lock);
  }
  gate_unlock();
}

void lockdep_unlock(struct spinlock *lock) {
  uint32_t cpu;
  struct lockdep_cpu *st;

  if (!lockdep_ready || lock == NULL) {
    return;
  }
  {
    struct cpu_local *c = cpu_local();
    cpu = c != NULL ? c->cpu_index : 0;
  }
  if (cpu >= LOCKDEP_MAX_CPUS) {
    return;
  }
  gate_lock();
  st = &cpu_state[cpu];
  if (st->depth == 0) {
    lockdep_report("unlock-without-lock", lock);
    gate_unlock();
    return;
  }
  /* Pop the most recent matching lock (supports nested different locks). */
  for (size_t i = st->depth; i > 0; i--) {
    if (st->held[i - 1] == lock) {
      for (size_t j = i - 1; j + 1 < st->depth; j++) {
        st->held[j] = st->held[j + 1];
      }
      st->depth--;
      st->held[st->depth] = NULL;
      gate_unlock();
      return;
    }
  }
  lockdep_report("unlock-not-held", lock);
  gate_unlock();
}

bool lockdep_selftest(void) {
  static struct spinlock a = SPINLOCK_INIT("ld_a");
  static struct spinlock b = SPINLOCK_INIT("ld_b");
  uint64_t before;
  uint64_t after;
  uint64_t flags;

  if (!lockdep_ready) {
    printk("atto: lockdep selftest skipped (disabled)\n");
    return true;
  }
  printk("atto: lockdep selftest start\n");
  before = lockdep_errors();

  /* Establish order A -> B. */
  flags = spin_lock_irqsave(&a);
  spin_lock(&b);
  spin_unlock(&b);
  spin_unlock_irqrestore(&a, flags);

  /* Deliberate inversion: B -> A. */
  flags = spin_lock_irqsave(&b);
  spin_lock(&a);
  spin_unlock(&a);
  spin_unlock_irqrestore(&b, flags);

  after = lockdep_errors();
  if (after <= before) {
    printk("atto: lockdep inversion NOT detected\n");
    return false;
  }
  printk("atto: lockdep inversion detected errors=%lu\n", (unsigned long)after);
  return true;
}

#endif

#ifndef ATTO_EMPTY_TU
#define ATTO_EMPTY_TU
#endif
typedef int atto_empty_translation_unit;
