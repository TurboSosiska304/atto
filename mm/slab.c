/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/fault_inject.h>
#include <atto/kasan.h>
#include <atto/phys.h>
#include <atto/printk.h>
#include <atto/slab.h>
#include <atto/spinlock.h>
#include <atto/string.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define SLAB_CACHE_COUNT 9
#define SLAB_MAX_SLABS 256
#define KMALLOC_LARGE_MAGIC 0x4b4d414c554c4c55ULL

struct kmalloc_large {
  uint64_t magic;
  uint32_t order;
  uint32_t reserved;
};

struct kmem_cache;

struct slab {
  struct slab *next;
  struct kmem_cache *cache;
  void *free_list;
  size_t free_count;
  uint64_t page;
};

struct kmem_cache {
  size_t object_size;
  struct slab *partial;
};

static struct kmem_cache caches[SLAB_CACHE_COUNT];
static struct slab slabs[SLAB_MAX_SLABS];
static size_t slab_count;
static bool is_initialized;
static struct spinlock slab_lock = SPINLOCK_INIT("slab");

static const size_t cache_sizes[SLAB_CACHE_COUNT] = {
    8, 16, 32, 64, 128, 256, 512, 1024, 2048,
};

static struct slab *slab_create(struct kmem_cache *cache) {
  struct slab *slab;
  uint8_t *base;
  size_t objects;
  size_t index;
  uint64_t page;

  if (slab_count >= SLAB_MAX_SLABS)
    return NULL;

  page = phys_alloc_order(0);
  if (page == 0)
    return NULL;

  base = phys_to_virt(page);
  objects = ATTO_PAGE_SIZE / cache->object_size;

  slab = &slabs[slab_count];
  slab_count++;

  slab->cache = cache;
  slab->page = page;
  slab->free_count = objects;
  slab->free_list = base;

  for (index = 0; index < objects; index++) {
    void **object = (void **)(base + index * cache->object_size);
    void *next = NULL;

    if (index + 1 < objects)
      next = base + (index + 1) * cache->object_size;

    *object = next;
  }

  slab->next = cache->partial;
  cache->partial = slab;

  return slab;
}

static void *slab_alloc(struct kmem_cache *cache) {
  struct slab *slab = cache->partial;
  void *object;

  while (slab != NULL && slab->free_count == 0)
    slab = slab->next;

  if (slab == NULL) {
    slab = slab_create(cache);
    if (slab == NULL)
      return NULL;
  }

  object = slab->free_list;
  slab->free_list = *(void **)object;
  slab->free_count--;
  return object;
}

static void slab_free_raw(void *pointer) {
  uint64_t page;
  size_t index;

  page = virt_to_phys(pointer) & ~(ATTO_PAGE_SIZE - 1);
  for (index = 0; index < slab_count; index++) {
    struct slab *slab = &slabs[index];
    uintptr_t offset;

    if (slab->page != page)
      continue;

    offset = (uintptr_t)pointer - (uintptr_t)phys_to_virt(page);
    if (offset >= ATTO_PAGE_SIZE || offset % slab->cache->object_size != 0) {
      return;
    }

    *(void **)pointer = slab->free_list;
    slab->free_list = pointer;
    slab->free_count++;
    return;
  }

  {
    struct kmalloc_large *hdr = (struct kmalloc_large *)phys_to_virt(page);

    if (hdr->magic == KMALLOC_LARGE_MAGIC) {
      uint32_t order = hdr->order;
      hdr->magic = 0;
      phys_free_order(page, (unsigned int)order);
    }
  }
}

void slab_init(void) {
  size_t index;

  slab_count = 0;

  for (index = 0; index < SLAB_CACHE_COUNT; index++) {
    caches[index].object_size = cache_sizes[index];
    caches[index].partial = NULL;
  }

  is_initialized = true;
}

static unsigned int kmalloc_order_for(size_t size) {
  size_t need = (size + sizeof(struct kmalloc_large) + ATTO_PAGE_SIZE - 1) /
                ATTO_PAGE_SIZE;
  unsigned int order = 0;
  size_t pages = 1;

  while (pages < need && order < ATTO_MAX_ORDER) {
    order++;
    pages <<= 1;
  }
  if (pages < need)
    return (unsigned int)-1;
  return order;
}

static void *kmalloc_raw(size_t size) {
  size_t index;
  void *object;

  if (!is_initialized || size == 0)
    return NULL;
  if (fault_inject_should_fail(FAULT_INJECT_KMALLOC))
    return NULL;

  for (index = 0; index < SLAB_CACHE_COUNT; index++) {
    if (caches[index].object_size >= size) {
      object = slab_alloc(&caches[index]);
      return object;
    }
  }

  {
    unsigned int order = kmalloc_order_for(size);
    uint64_t page;
    struct kmalloc_large *hdr;

    if (order == (unsigned int)-1 || order > ATTO_MAX_ORDER)
      return NULL;
    page = phys_alloc_order(order);
    if (page == 0)
      return NULL;
    hdr = (struct kmalloc_large *)phys_to_virt(page);
    hdr->magic = KMALLOC_LARGE_MAGIC;
    hdr->order = (uint32_t)order;
    hdr->reserved = 0;
    return (void *)(hdr + 1);
  }
}

#ifdef CONFIG_ATTO_KASAN

static size_t kasan_slab_usable(const void *pointer) {
  uint64_t page = virt_to_phys(pointer) & ~(ATTO_PAGE_SIZE - 1);
  size_t index;

  for (index = 0; index < slab_count; index++) {
    const struct slab *slab_entry = &slabs[index];
    uintptr_t offset;

    if (slab_entry->page != page)
      continue;
    offset = (uintptr_t)pointer - (uintptr_t)phys_to_virt(page);
    if (offset >= ATTO_PAGE_SIZE ||
        offset % slab_entry->cache->object_size != 0)
      return 0;
    return slab_entry->cache->object_size;
  }
  {
    const struct kmalloc_large *hdr =
        (const struct kmalloc_large *)phys_to_virt(page);
    if (hdr->magic == KMALLOC_LARGE_MAGIC) {
      return ((size_t)1 << (hdr->order + ATTO_PAGE_SHIFT)) -
             sizeof(struct kmalloc_large);
    }
  }
  return 0;
}

void *kmalloc(size_t size) {
  uint64_t flags;
  void *raw;
  size_t total;
  uint8_t *base;

  if (!is_initialized || size == 0)
    return NULL;
  total = size + KASAN_REDZONE_SIZE * 2;
  flags = spin_lock_irqsave(&slab_lock);
  raw = kmalloc_raw(total);
  if (raw == NULL) {
    spin_unlock_irqrestore(&slab_lock, flags);
    return NULL;
  }
  base = (uint8_t *)raw;
  kasan_poison(base, KASAN_REDZONE_SIZE, KASAN_POISON_REDZONE);
  kasan_poison(base + KASAN_REDZONE_SIZE, size, KASAN_POISON_ALLOC);
  kasan_poison(base + KASAN_REDZONE_SIZE + size, KASAN_REDZONE_SIZE,
               KASAN_POISON_REDZONE);
  /* poison tail up to usable size as redzone too */
  {
    size_t usable = kasan_slab_usable(raw);
    if (usable > total) {
      kasan_poison(base + total, usable - total, KASAN_POISON_REDZONE);
    }
  }
  kasan_record_alloc(base + KASAN_REDZONE_SIZE, size);
  spin_unlock_irqrestore(&slab_lock, flags);
  return base + KASAN_REDZONE_SIZE;
}

void kfree(void *pointer) {
  uint64_t flags;
  uint8_t *base;
  size_t usable;
  size_t user_size;

  if (!is_initialized || pointer == NULL)
    return;

  flags = spin_lock_irqsave(&slab_lock);
  base = (uint8_t *)pointer - KASAN_REDZONE_SIZE;
  usable = kasan_slab_usable(base);
  if (usable < KASAN_REDZONE_SIZE * 2) {
    spin_unlock_irqrestore(&slab_lock, flags);
    kasan_report("invalid-free", pointer, 0);
    return;
  }
  user_size = usable - KASAN_REDZONE_SIZE * 2;

  if (!kasan_check_poison(base, KASAN_REDZONE_SIZE, KASAN_POISON_REDZONE) ||
      !kasan_check_poison(base + KASAN_REDZONE_SIZE + user_size,
                          usable - (KASAN_REDZONE_SIZE + user_size),
                          KASAN_POISON_REDZONE)) {
    kasan_report("slab-redzone-overflow", pointer, user_size);
  }
  if (kasan_was_freed(pointer) &&
      kasan_check_poison(base + KASAN_REDZONE_SIZE, user_size,
                         KASAN_POISON_FREE)) {
    kasan_report("double-free", pointer, user_size);
  }

  kasan_poison(base + KASAN_REDZONE_SIZE, user_size, KASAN_POISON_FREE);
  kasan_record_free(pointer);

  if (kasan_quarantine_size() >= 256) {
    void *old = kasan_quarantine_pop();
    if (old != NULL) {
      slab_free_raw(old);
    }
  }
  /* Store raw base in quarantine; release slab lock around kasan lock. */
  spin_unlock_irqrestore(&slab_lock, flags);
  kasan_quarantine_push(base, usable);
  if (kasan_quarantine_size() > 256) {
    /* Should not happen, but keep bounded. */
    void *old = kasan_quarantine_pop();
    if (old != NULL) {
      uint64_t f = spin_lock_irqsave(&slab_lock);
      slab_free_raw(old);
      spin_unlock_irqrestore(&slab_lock, f);
    }
  }
}

bool kasan_test_slab(void) {
  uint64_t before;
  uint64_t after;
  uint8_t *p;
  uint8_t *q;
  void *old;

  if (!kasan_enabled())
    return true;

  before = kasan_errors();
  p = (uint8_t *)kmalloc(32);
  if (p == NULL) {
    printk("atto: kasan test alloc failed\n");
    return false;
  }
  /* Deliberate overflow into right redzone. */
  p[32] = 0x5a;
  kfree(p);
  after = kasan_errors();
  if (after <= before) {
    printk("atto: kasan slab overflow NOT detected\n");
    return false;
  }
  printk("atto: kasan slab overflow detected\n");

  /* Deliberate use-after-free: free, corrupt quarantined object, drain. */
  before = kasan_errors();
  q = (uint8_t *)kmalloc(32);
  if (q == NULL) {
    printk("atto: kasan test alloc2 failed\n");
    return false;
  }
  for (size_t i = 0; i < 32; i++)
    q[i] = (uint8_t)i;
  kfree(q);
  /* q is in quarantine and poisoned; corrupt it to simulate UAF write. */
  q[0] = 0x99;
  /* Drain quarantine to trigger check. */
  while ((old = kasan_quarantine_pop()) != NULL) {
    uint64_t f = spin_lock_irqsave(&slab_lock);
    slab_free_raw(old);
    spin_unlock_irqrestore(&slab_lock, f);
  }
  after = kasan_errors();
  if (after <= before) {
    printk("atto: kasan slab uaf NOT detected\n");
    return false;
  }
  printk("atto: kasan slab uaf detected\n");
  return true;
}

#else

void *kmalloc(size_t size) {
  uint64_t flags;
  void *object;

  flags = spin_lock_irqsave(&slab_lock);
  object = kmalloc_raw(size);
  spin_unlock_irqrestore(&slab_lock, flags);
  return object;
}

void kfree(void *pointer) {
  uint64_t flags;

  if (!is_initialized || pointer == NULL)
    return;
  flags = spin_lock_irqsave(&slab_lock);
  slab_free_raw(pointer);
  spin_unlock_irqrestore(&slab_lock, flags);
}

#endif
