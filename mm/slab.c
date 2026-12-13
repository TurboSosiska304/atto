/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/phys.h>
#include <atto/slab.h>
#include <atto/spinlock.h>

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

void *kmalloc(size_t size) {
  size_t index;
  void *object;
  uint64_t flags;

  if (!is_initialized || size == 0)
    return NULL;

  for (index = 0; index < SLAB_CACHE_COUNT; index++) {
    if (caches[index].object_size >= size) {
      flags = spin_lock_irqsave(&slab_lock);
      object = slab_alloc(&caches[index]);
      spin_unlock_irqrestore(&slab_lock, flags);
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

void kfree(void *pointer) {
  uint64_t page;
  size_t index;
  uint64_t flags;

  if (!is_initialized || pointer == NULL)
    return;

  page = virt_to_phys(pointer) & ~(ATTO_PAGE_SIZE - 1);

  flags = spin_lock_irqsave(&slab_lock);
  for (index = 0; index < slab_count; index++) {
    struct slab *slab = &slabs[index];
    uintptr_t offset;

    if (slab->page != page)
      continue;

    offset = (uintptr_t)pointer - (uintptr_t)phys_to_virt(page);
    if (offset >= ATTO_PAGE_SIZE || offset % slab->cache->object_size != 0) {
      spin_unlock_irqrestore(&slab_lock, flags);
      return;
    }

    *(void **)pointer = slab->free_list;
    slab->free_list = pointer;
    slab->free_count++;
    spin_unlock_irqrestore(&slab_lock, flags);
    return;
  }
  spin_unlock_irqrestore(&slab_lock, flags);

  {
    struct kmalloc_large *hdr = (struct kmalloc_large *)phys_to_virt(page);

    if (hdr->magic == KMALLOC_LARGE_MAGIC) {
      uint32_t order = hdr->order;
      hdr->magic = 0;
      phys_free_order(page, (unsigned int)order);
    }
  }
}
