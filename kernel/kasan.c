/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/kasan.h>
#include <atto/phys.h>
#include <atto/printk.h>
#include <atto/slab.h>
#include <atto/spinlock.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef CONFIG_ATTO_KASAN

#define KASAN_QUARANTINE_MAX 256
#define KASAN_TRACK_MAX 1024

struct kasan_track {
  const void *ptr;
  size_t size;
  bool freed;
  bool valid;
};

struct kasan_quarantine_entry {
  void *ptr;
  size_t size;
};

static struct kasan_track tracks[KASAN_TRACK_MAX];
static struct kasan_quarantine_entry quarantine[KASAN_QUARANTINE_MAX];
static size_t quarantine_head;
static size_t quarantine_count;
static struct spinlock kasan_lock = SPINLOCK_INIT("kasan");
static uint64_t kasan_errors_count;
static bool kasan_ready;

static void kasan_memset(void *ptr, uint8_t value, size_t size) {
  uint8_t *p = (uint8_t *)ptr;
  size_t i;

  for (i = 0; i < size; i++) {
    p[i] = value;
  }
}

static bool kasan_memcheck(const uint8_t *p, uint8_t value, size_t size) {
  size_t i;

  for (i = 0; i < size; i++) {
    if (p[i] != value) {
      return false;
    }
  }
  return true;
}

void kasan_init(void) {
  uint64_t flags = spin_lock_irqsave(&kasan_lock);

  quarantine_head = 0;
  quarantine_count = 0;
  kasan_errors_count = 0;
  for (size_t i = 0; i < KASAN_TRACK_MAX; i++) {
    tracks[i].ptr = NULL;
    tracks[i].size = 0;
    tracks[i].freed = false;
    tracks[i].valid = false;
  }
  kasan_ready = true;
  spin_unlock_irqrestore(&kasan_lock, flags);
  printk("atto: kasan enabled (redzones=%u quarantine=%u)\n",
         (unsigned int)KASAN_REDZONE_SIZE, (unsigned int)KASAN_QUARANTINE_MAX);
}

bool kasan_enabled(void) {
  return kasan_ready;
}

void kasan_poison(void *ptr, size_t size, uint8_t value) {
  if (ptr == NULL || size == 0) {
    return;
  }
  kasan_memset(ptr, value, size);
}

bool kasan_check_poison(const void *ptr, size_t size, uint8_t value) {
  if (ptr == NULL || size == 0) {
    return true;
  }
  return kasan_memcheck((const uint8_t *)ptr, value, size);
}

bool kasan_check_redzones(const void *ptr, size_t size) {
  const uint8_t *base = (const uint8_t *)ptr;
  bool left;
  bool right;

  (void)size;
  left = kasan_memcheck(base, KASAN_POISON_REDZONE, KASAN_REDZONE_SIZE);
  right = kasan_memcheck(base + KASAN_REDZONE_SIZE + size, KASAN_POISON_REDZONE,
                         KASAN_REDZONE_SIZE);
  return left && right;
}

void kasan_report(const char *kind, const void *ptr, size_t size) {
  uint64_t flags = spin_lock_irqsave(&kasan_lock);

  kasan_errors_count++;
  spin_unlock_irqrestore(&kasan_lock, flags);
  printk("atto: kasan: %s ptr=%p size=%lu errors=%lu\n",
         kind != NULL ? kind : "error", ptr, (unsigned long)size,
         (unsigned long)kasan_errors_count);
}

static struct kasan_track *track_find_locked(const void *ptr) {
  for (size_t i = 0; i < KASAN_TRACK_MAX; i++) {
    if (tracks[i].valid && tracks[i].ptr == ptr) {
      return &tracks[i];
    }
  }
  return NULL;
}

static struct kasan_track *track_alloc_slot_locked(void) {
  for (size_t i = 0; i < KASAN_TRACK_MAX; i++) {
    if (!tracks[i].valid) {
      return &tracks[i];
    }
  }
  /* Reuse a freed slot if needed. */
  for (size_t i = 0; i < KASAN_TRACK_MAX; i++) {
    if (tracks[i].freed) {
      return &tracks[i];
    }
  }
  return &tracks[0];
}

void kasan_record_alloc(void *ptr, size_t size) {
  uint64_t flags;
  struct kasan_track *t;

  if (ptr == NULL || !kasan_ready) {
    return;
  }
  flags = spin_lock_irqsave(&kasan_lock);
  t = track_find_locked(ptr);
  if (t == NULL) {
    t = track_alloc_slot_locked();
  }
  t->ptr = ptr;
  t->size = size;
  t->freed = false;
  t->valid = true;
  spin_unlock_irqrestore(&kasan_lock, flags);
}

void kasan_record_free(void *ptr) {
  uint64_t flags;
  struct kasan_track *t;

  if (ptr == NULL || !kasan_ready) {
    return;
  }
  flags = spin_lock_irqsave(&kasan_lock);
  t = track_find_locked(ptr);
  if (t != NULL) {
    t->freed = true;
  }
  spin_unlock_irqrestore(&kasan_lock, flags);
}

bool kasan_was_freed(const void *ptr) {
  uint64_t flags;
  struct kasan_track *t;
  bool freed = false;

  if (ptr == NULL || !kasan_ready) {
    return false;
  }
  flags = spin_lock_irqsave(&kasan_lock);
  t = track_find_locked(ptr);
  if (t != NULL) {
    freed = t->freed;
  }
  spin_unlock_irqrestore(&kasan_lock, flags);
  return freed;
}

void kasan_quarantine_push(void *ptr, size_t size) {
  uint64_t flags;
  size_t slot;

  if (ptr == NULL || !kasan_ready) {
    return;
  }
  flags = spin_lock_irqsave(&kasan_lock);
  if (quarantine_count >= KASAN_QUARANTINE_MAX) {
    spin_unlock_irqrestore(&kasan_lock, flags);
    /* Quarantine full: caller should do real free after checking. */
    return;
  }
  slot = (quarantine_head + quarantine_count) % KASAN_QUARANTINE_MAX;
  quarantine[slot].ptr = ptr;
  quarantine[slot].size = size;
  quarantine_count++;
  spin_unlock_irqrestore(&kasan_lock, flags);
}

void *kasan_quarantine_pop(void) {
  uint64_t flags;
  struct kasan_quarantine_entry entry;

  if (!kasan_ready) {
    return NULL;
  }
  flags = spin_lock_irqsave(&kasan_lock);
  if (quarantine_count == 0) {
    spin_unlock_irqrestore(&kasan_lock, flags);
    return NULL;
  }
  entry = quarantine[quarantine_head];
  quarantine_head = (quarantine_head + 1) % KASAN_QUARANTINE_MAX;
  quarantine_count--;
  spin_unlock_irqrestore(&kasan_lock, flags);
  /* Check that quarantined memory was not modified (UAF write). */
  {
    uint8_t *base = (uint8_t *)entry.ptr;
    size_t usable = entry.size;
    if (usable > KASAN_REDZONE_SIZE * 2) {
      size_t user_size = usable - KASAN_REDZONE_SIZE * 2;
      if (!kasan_check_poison(base + KASAN_REDZONE_SIZE, user_size,
                              KASAN_POISON_FREE)) {
        kasan_report("use-after-free (quarantine corruption)", entry.ptr,
                     user_size);
      }
      if (!kasan_check_poison(base, KASAN_REDZONE_SIZE, KASAN_POISON_REDZONE) ||
          !kasan_check_poison(base + KASAN_REDZONE_SIZE + user_size,
                              usable - (KASAN_REDZONE_SIZE + user_size),
                              KASAN_POISON_REDZONE)) {
        kasan_report("slab-redzone-corrupted-in-quarantine", entry.ptr,
                     user_size);
      }
    }
  }
  return entry.ptr;
}

size_t kasan_quarantine_size(void) {
  uint64_t flags;
  size_t count;

  if (!kasan_ready) {
    return 0;
  }
  flags = spin_lock_irqsave(&kasan_lock);
  count = quarantine_count;
  spin_unlock_irqrestore(&kasan_lock, flags);
  return count;
}

uint64_t kasan_errors(void) {
  uint64_t flags;
  uint64_t count;

  flags = spin_lock_irqsave(&kasan_lock);
  count = kasan_errors_count;
  spin_unlock_irqrestore(&kasan_lock, flags);
  return count;
}

bool kasan_test_page(void) {
  uint64_t before;
  uint64_t after;
  uint64_t page;

  if (!kasan_ready)
    return true;
  before = kasan_errors();
  page = phys_alloc_page();
  if (page == 0) {
    printk("atto: kasan page test alloc failed\n");
    return false;
  }
  phys_free_page(page);
  /* Deliberate double free; kasan should detect and refuse. */
  phys_free_page(page);
  after = kasan_errors();
  if (after <= before) {
    printk("atto: kasan page double-free NOT detected\n");
    return false;
  }
  printk("atto: kasan page double-free detected\n");
  return true;
}

bool kasan_selftest(void) {
  if (!kasan_ready) {
    printk("atto: kasan selftest skipped (disabled)\n");
    return true;
  }
  printk("atto: kasan selftest start\n");
  if (!kasan_test_slab()) {
    printk("atto: kasan selftest FAILED\n");
    return false;
  }
  if (!kasan_test_page()) {
    printk("atto: kasan selftest FAILED\n");
    return false;
  }
  printk("atto: kasan selftest ok errors=%lu\n", (unsigned long)kasan_errors());
  return true;
}

#endif

#ifndef ATTO_EMPTY_TU
#define ATTO_EMPTY_TU
#endif
typedef int atto_empty_translation_unit;
