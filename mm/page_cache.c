/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

/*
 * Generic page cache.
 *
 * The cache maps (owner, page index) to a physical page. Owners are stable
 * identities chosen by the filesystem (an inode or a block device); the page
 * index is the byte offset divided by ATTO_PAGE_SIZE. The cache itself does
 * not read or write storage: the filesystem loads a page and inserts it, and
 * page_cache_flush() asks the filesystem to write dirty pages back.
 *
 * The lock protects the hash chains, the LRU list and the reference counts.
 * The map and free callbacks must not call back into the same cache.
 */

#include <atto/errno.h>
#include <atto/fault_inject.h>
#include <atto/page_cache.h>
#include <atto/phys.h>
#include <atto/spinlock.h>
#include <atto/string.h>
#include <atto/trace.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define PAGE_CACHE_HASH_MIX 0x9e3779b97f4a7c15ULL

static struct spinlock page_cache_lock = SPINLOCK_INIT("page_cache");

static size_t hash_index(const struct page_cache *cache, const void *owner,
                         uint64_t index) {
  uint64_t value = (uint64_t)(uintptr_t)owner;

  value ^= index * PAGE_CACHE_HASH_MIX;
  value ^= value >> 29;
  return (size_t)(value % cache->bucket_count);
}

static void lru_unlink(struct page_cache *cache, int slot) {
  struct page_cache_page *entry = &cache->entries[slot];

  if (entry->lru_prev != PAGE_CACHE_NO_ENTRY)
    cache->entries[entry->lru_prev].lru_next = entry->lru_next;
  else
    cache->lru_head = entry->lru_next;
  if (entry->lru_next != PAGE_CACHE_NO_ENTRY)
    cache->entries[entry->lru_next].lru_prev = entry->lru_prev;
  else
    cache->lru_tail = entry->lru_prev;
  entry->lru_prev = PAGE_CACHE_NO_ENTRY;
  entry->lru_next = PAGE_CACHE_NO_ENTRY;
}

static void lru_push_head(struct page_cache *cache, int slot) {
  struct page_cache_page *entry = &cache->entries[slot];

  entry->lru_prev = PAGE_CACHE_NO_ENTRY;
  entry->lru_next = cache->lru_head;
  if (cache->lru_head != PAGE_CACHE_NO_ENTRY)
    cache->entries[cache->lru_head].lru_prev = slot;
  else
    cache->lru_tail = slot;
  cache->lru_head = slot;
}

static void hash_unlink(struct page_cache *cache, int slot) {
  struct page_cache_page *entry = &cache->entries[slot];
  size_t bucket = hash_index(cache, entry->owner, entry->index);
  int *link = &cache->buckets[bucket];

  while (*link != PAGE_CACHE_NO_ENTRY) {
    if (*link == slot) {
      *link = entry->hash_next;
      entry->hash_next = PAGE_CACHE_NO_ENTRY;
      return;
    }
    link = &cache->entries[*link].hash_next;
  }
}

static void hash_insert(struct page_cache *cache, int slot) {
  struct page_cache_page *entry = &cache->entries[slot];
  size_t bucket = hash_index(cache, entry->owner, entry->index);

  entry->hash_next = cache->buckets[bucket];
  cache->buckets[bucket] = slot;
}

static int find_slot(const struct page_cache *cache, const void *owner,
                     uint64_t index) {
  size_t bucket = hash_index(cache, owner, index);
  int slot = cache->buckets[bucket];

  while (slot != PAGE_CACHE_NO_ENTRY) {
    const struct page_cache_page *entry = &cache->entries[slot];

    if (entry->owner == owner && entry->index == index)
      return slot;
    slot = entry->hash_next;
  }
  return PAGE_CACHE_NO_ENTRY;
}

static void entry_release(struct page_cache *cache, int slot) {
  struct page_cache_page *entry = &cache->entries[slot];

  entry->owner = NULL;
  entry->index = 0;
  entry->phys = 0;
  entry->refs = 0;
  entry->dirty = false;
  entry->dirty_seq = 0;
  entry->valid = false;
  entry->hash_next = PAGE_CACHE_NO_ENTRY;
  entry->lru_prev = PAGE_CACHE_NO_ENTRY;
  entry->lru_next = PAGE_CACHE_NO_ENTRY;
  entry->free_next = cache->free_head;
  cache->free_head = slot;
  cache->count--;
}

static int take_free_slot(struct page_cache *cache) {
  int slot = cache->free_head;

  if (slot != PAGE_CACHE_NO_ENTRY) {
    cache->free_head = cache->entries[slot].free_next;
    cache->entries[slot].free_next = PAGE_CACHE_NO_ENTRY;
    cache->entries[slot].valid = true;
    cache->count++;
  }
  return slot;
}

static bool evict_one(struct page_cache *cache) {
  int slot = cache->lru_tail;

  while (slot != PAGE_CACHE_NO_ENTRY) {
    struct page_cache_page *entry = &cache->entries[slot];

    if (entry->refs == 0 && !entry->dirty) {
      uint64_t phys = entry->phys;

      hash_unlink(cache, slot);
      lru_unlink(cache, slot);
      entry_release(cache, slot);
      cache->stats.evictions++;
      if (cache->ops->free != NULL)
        cache->ops->free(cache->context, phys);
      return true;
    }
    slot = entry->lru_prev;
  }
  return false;
}

void page_cache_set_writeback(struct page_cache *cache,
                              page_cache_write_fn write, void *context) {
  if (cache == NULL)
    return;
  spin_lock(&page_cache_lock);
  cache->writeback = write;
  cache->writeback_context = context;
  spin_unlock(&page_cache_lock);
}

bool page_cache_init(struct page_cache *cache, struct page_cache_page *entries,
                     size_t capacity, int *buckets, size_t bucket_count,
                     const struct page_cache_ops *ops, void *context) {
  size_t index;

  if (cache == NULL || entries == NULL || capacity == 0 || buckets == NULL ||
      bucket_count == 0 || ops == NULL)
    return false;

  cache->entries = entries;
  cache->capacity = capacity;
  cache->buckets = buckets;
  cache->bucket_count = bucket_count;
  cache->ops = ops;
  cache->context = context;
  cache->count = 0;
  cache->lru_head = PAGE_CACHE_NO_ENTRY;
  cache->lru_tail = PAGE_CACHE_NO_ENTRY;
  cache->free_head = 0;
  cache->stats.hits = 0;
  cache->stats.misses = 0;
  cache->stats.insertions = 0;
  cache->stats.evictions = 0;
  cache->stats.flushes = 0;
  cache->stats.readahead = 0;
  cache->stats.writebacks = 0;
  cache->stats.writeback_errors = 0;
  cache->stats.dirty = 0;
  cache->writeback = NULL;
  cache->writeback_context = NULL;

  for (index = 0; index < bucket_count; index++)
    buckets[index] = PAGE_CACHE_NO_ENTRY;

  for (index = 0; index < capacity; index++) {
    struct page_cache_page *entry = &entries[index];

    entry->owner = NULL;
    entry->index = 0;
    entry->phys = 0;
    entry->refs = 0;
    entry->valid = false;
    entry->dirty = false;
    entry->dirty_seq = 0;
    entry->hash_next = PAGE_CACHE_NO_ENTRY;
    entry->lru_prev = PAGE_CACHE_NO_ENTRY;
    entry->lru_next = PAGE_CACHE_NO_ENTRY;
    entry->free_next =
        index + 1 < capacity ? (int)(index + 1) : PAGE_CACHE_NO_ENTRY;
  }
  return true;
}

struct page_cache_page *page_cache_lookup(struct page_cache *cache,
                                          const void *owner, uint64_t index) {
  int slot;
  struct page_cache_page *entry;

  if (cache == NULL || owner == NULL)
    return NULL;

  spin_lock(&page_cache_lock);
  slot = find_slot(cache, owner, index);
  if (slot == PAGE_CACHE_NO_ENTRY) {
    cache->stats.misses++;
    spin_unlock(&page_cache_lock);
    trace_point(TRACE_PAGE_CACHE, 2, index, 0);
    return NULL;
  }

  entry = &cache->entries[slot];
  entry->refs++;
  lru_unlink(cache, slot);
  lru_push_head(cache, slot);
  cache->stats.hits++;
  spin_unlock(&page_cache_lock);
  trace_point(TRACE_PAGE_CACHE, 1, index, 1);
  return entry;
}

struct page_cache_page *page_cache_get_page(
    struct page_cache *cache, const void *owner, uint64_t index,
    int (*load)(void *context, const void *owner, uint64_t index, void *page),
    void *context, int *error) {
  struct page_cache_page *page;
  uint64_t phys;
  void *data;
  int result;

  if (error != NULL)
    *error = 0;
  if (cache == NULL || owner == NULL || load == NULL) {
    if (error != NULL)
      *error = -EINVAL;
    return NULL;
  }

  page = page_cache_lookup(cache, owner, index);
  if (page != NULL)
    return page;

  if (fault_inject_should_fail(FAULT_INJECT_PAGE_CACHE)) {
    if (error != NULL)
      *error = -ENOMEM;
    return NULL;
  }
  phys = cache->ops->alloc(cache->context);
  if (phys == 0) {
    if (error != NULL)
      *error = -ENOMEM;
    return NULL;
  }
  data = cache->ops->map(cache->context, phys);
  if (data == NULL) {
    if (cache->ops->free != NULL)
      cache->ops->free(cache->context, phys);
    if (error != NULL)
      *error = -EIO;
    return NULL;
  }
  memset(data, 0, ATTO_PAGE_SIZE);
  result = load(context, owner, index, data);
  if (result < 0) {
    if (cache->ops->free != NULL)
      cache->ops->free(cache->context, phys);
    if (error != NULL)
      *error = result;
    return NULL;
  }

  {
    bool inserted = false;

    page = page_cache_insert(cache, owner, index, phys, false, &inserted);
    if (page == NULL) {
      if (cache->ops->free != NULL)
        cache->ops->free(cache->context, phys);
      if (error != NULL)
        *error = -ENOMEM;
      return NULL;
    }
    if (!inserted && cache->ops->free != NULL)
      cache->ops->free(cache->context, phys);
  }
  return page;
}

static int find_dirty_victim(struct page_cache *cache) {
  int slot = cache->lru_tail;

  while (slot != PAGE_CACHE_NO_ENTRY) {
    struct page_cache_page *entry = &cache->entries[slot];

    if (entry->refs == 0 && entry->dirty)
      return slot;
    slot = entry->lru_prev;
  }
  return PAGE_CACHE_NO_ENTRY;
}

static bool writeback_slot(struct page_cache *cache, int slot) {
  struct page_cache_page *entry = &cache->entries[slot];
  page_cache_write_fn write;
  void *context;
  const void *owner;
  uint64_t index;
  uint32_t dirty_seq;
  void *data;
  bool ok;

  if (!entry->valid || !entry->dirty || entry->refs != 0)
    return false;
  write = cache->writeback;
  context = cache->writeback_context;
  if (write == NULL)
    return false;
  entry->refs++;
  owner = entry->owner;
  index = entry->index;
  dirty_seq = entry->dirty_seq;
  data = cache->ops->map(cache->context, entry->phys);
  spin_unlock(&page_cache_lock);

  ok = (data != NULL && write(context, owner, index, data, ATTO_PAGE_SIZE));

  spin_lock(&page_cache_lock);
  entry = &cache->entries[slot];
  if (entry->refs > 0)
    entry->refs--;
  if (ok && entry->valid && entry->owner == owner && entry->index == index &&
      entry->dirty && entry->dirty_seq == dirty_seq) {
    entry->dirty = false;
    if (cache->stats.dirty > 0)
      cache->stats.dirty--;
    cache->stats.flushes++;
    cache->stats.writebacks++;
  } else if (!ok) {
    cache->stats.writeback_errors++;
  }
  return ok;
}

static bool reclaim_one(struct page_cache *cache) {
  int slot;

  if (evict_one(cache))
    return true;

  slot = find_dirty_victim(cache);
  if (slot == PAGE_CACHE_NO_ENTRY)
    return false;
  if (!writeback_slot(cache, slot))
    return false;
  return evict_one(cache);
}

struct page_cache_page *page_cache_insert(struct page_cache *cache,
                                          const void *owner, uint64_t index,
                                          uint64_t phys, bool dirty,
                                          bool *inserted) {
  int slot;
  struct page_cache_page *entry;

  if (inserted != NULL)
    *inserted = false;
  if (cache == NULL || owner == NULL || phys == 0)
    return NULL;

  spin_lock(&page_cache_lock);
  slot = find_slot(cache, owner, index);
  if (slot != PAGE_CACHE_NO_ENTRY) {
    entry = &cache->entries[slot];
    entry->refs++;
    lru_unlink(cache, slot);
    lru_push_head(cache, slot);
    cache->stats.hits++;
    spin_unlock(&page_cache_lock);
    return entry;
  }

  slot = take_free_slot(cache);
  if (slot == PAGE_CACHE_NO_ENTRY) {
    if (!reclaim_one(cache) ||
        (slot = take_free_slot(cache)) == PAGE_CACHE_NO_ENTRY) {
      spin_unlock(&page_cache_lock);
      return NULL;
    }
  }

  entry = &cache->entries[slot];
  entry->owner = owner;
  entry->index = index;
  entry->phys = phys;
  entry->refs = 1;
  entry->dirty = dirty;
  entry->valid = true;
  entry->hash_next = PAGE_CACHE_NO_ENTRY;
  hash_insert(cache, slot);
  lru_push_head(cache, slot);
  cache->stats.insertions++;
  if (dirty)
    cache->stats.dirty++;
  if (inserted != NULL)
    *inserted = true;
  spin_unlock(&page_cache_lock);
  return entry;
}

void page_cache_put(struct page_cache *cache, struct page_cache_page *page) {
  if (cache == NULL || page == NULL)
    return;

  spin_lock(&page_cache_lock);
  if (page->refs > 0)
    page->refs--;
  spin_unlock(&page_cache_lock);
}

void page_cache_mark_dirty(struct page_cache *cache,
                           struct page_cache_page *page) {
  if (cache == NULL || page == NULL)
    return;

  spin_lock(&page_cache_lock);
  if (page->valid) {
    page->dirty_seq++;
    if (!page->dirty) {
      page->dirty = true;
      cache->stats.dirty++;
    }
  }
  spin_unlock(&page_cache_lock);
}

bool page_cache_invalidate(struct page_cache *cache, const void *owner,
                           uint64_t index) {
  int slot;
  uint64_t phys;

  if (cache == NULL || owner == NULL)
    return false;

  spin_lock(&page_cache_lock);
  slot = find_slot(cache, owner, index);
  if (slot == PAGE_CACHE_NO_ENTRY || cache->entries[slot].refs != 0 ||
      cache->entries[slot].dirty) {
    spin_unlock(&page_cache_lock);
    return false;
  }

  phys = cache->entries[slot].phys;
  hash_unlink(cache, slot);
  lru_unlink(cache, slot);
  entry_release(cache, slot);
  spin_unlock(&page_cache_lock);

  if (cache->ops->free != NULL)
    cache->ops->free(cache->context, phys);
  return true;
}

size_t page_cache_invalidate_owner(struct page_cache *cache,
                                   const void *owner) {
  size_t removed = 0;
  size_t index;

  if (cache == NULL || owner == NULL)
    return 0;

  spin_lock(&page_cache_lock);
  for (index = 0; index < cache->capacity; index++) {
    struct page_cache_page *entry = &cache->entries[index];
    uint64_t phys;

    if (!entry->valid || entry->owner != owner || entry->refs != 0 ||
        entry->dirty)
      continue;
    phys = entry->phys;
    hash_unlink(cache, (int)index);
    lru_unlink(cache, (int)index);
    entry_release(cache, (int)index);
    removed++;
    if (cache->ops->free != NULL)
      cache->ops->free(cache->context, phys);
  }
  spin_unlock(&page_cache_lock);
  return removed;
}

size_t page_cache_drop_owner(struct page_cache *cache, const void *owner) {
  size_t removed = 0;
  size_t index;

  if (cache == NULL || owner == NULL)
    return 0;

  spin_lock(&page_cache_lock);
  for (index = 0; index < cache->capacity; index++) {
    struct page_cache_page *entry = &cache->entries[index];
    uint64_t phys;

    if (!entry->valid || entry->owner != owner || entry->refs != 0)
      continue;
    phys = entry->phys;
    if (entry->dirty && cache->stats.dirty > 0)
      cache->stats.dirty--;
    hash_unlink(cache, (int)index);
    lru_unlink(cache, (int)index);
    entry_release(cache, (int)index);
    removed++;
    if (cache->ops->free != NULL)
      cache->ops->free(cache->context, phys);
  }
  spin_unlock(&page_cache_lock);
  return removed;
}

size_t page_cache_drop_owner_from(struct page_cache *cache, const void *owner,
                                  uint64_t first_page) {
  size_t removed = 0;
  size_t index;

  if (cache == NULL || owner == NULL)
    return 0;

  spin_lock(&page_cache_lock);
  for (index = 0; index < cache->capacity; index++) {
    struct page_cache_page *entry = &cache->entries[index];
    uint64_t phys;

    if (!entry->valid || entry->owner != owner || entry->refs != 0 ||
        entry->index < first_page)
      continue;
    phys = entry->phys;
    if (entry->dirty && cache->stats.dirty > 0)
      cache->stats.dirty--;
    hash_unlink(cache, (int)index);
    lru_unlink(cache, (int)index);
    entry_release(cache, (int)index);
    removed++;
    if (cache->ops->free != NULL)
      cache->ops->free(cache->context, phys);
  }
  spin_unlock(&page_cache_lock);
  return removed;
}

void page_cache_readahead(struct page_cache *cache, const void *owner,
                          uint64_t page_index, uint64_t file_pages,
                          struct page_cache_readahead *state,
                          int (*load)(void *context, const void *owner,
                                      uint64_t index, void *page),
                          void *context) {
  uint32_t window;
  uint64_t index;

  if (cache == NULL || owner == NULL || state == NULL || load == NULL)
    return;

  if (!state->valid) {
    state->last_page = page_index;
    state->window = 0;
    state->valid = true;
    return;
  }
  if (page_index == state->last_page)
    return;
  if (page_index != state->last_page + 1) {
    state->last_page = page_index;
    state->window = 0;
    return;
  }

  if (state->window == 0)
    state->window = 1;
  else if (state->window < PAGE_CACHE_RA_MAX)
    state->window *= 2;
  state->last_page = page_index;
  window = state->window;

  for (index = 1; index <= window; index++) {
    uint64_t target = page_index + index;
    struct page_cache_page *page;
    int slot;

    if (target >= file_pages)
      break;
    spin_lock(&page_cache_lock);
    slot = find_slot(cache, owner, target);
    spin_unlock(&page_cache_lock);
    if (slot != PAGE_CACHE_NO_ENTRY)
      continue;
    page = page_cache_get_page(cache, owner, target, load, context, NULL);
    if (page == NULL)
      break;
    page_cache_put(cache, page);
    spin_lock(&page_cache_lock);
    cache->stats.readahead++;
    spin_unlock(&page_cache_lock);
  }
}

bool page_cache_flush(struct page_cache *cache,
                      bool (*write)(void *context, const void *owner,
                                    uint64_t index, void *data, size_t size),
                      void *context) {
  size_t index;
  bool ok = true;

  if (cache == NULL || write == NULL)
    return false;

  for (index = 0; index < cache->capacity; index++) {
    struct page_cache_page *entry;
    const void *owner;
    uint64_t page_index;
    uint32_t dirty_seq;
    void *data;

    spin_lock(&page_cache_lock);
    entry = &cache->entries[index];
    if (!entry->valid || !entry->dirty) {
      spin_unlock(&page_cache_lock);
      continue;
    }
    entry->refs++;
    owner = entry->owner;
    page_index = entry->index;
    dirty_seq = entry->dirty_seq;
    data = cache->ops->map(cache->context, entry->phys);
    spin_unlock(&page_cache_lock);

    if (data == NULL ||
        !write(context, owner, page_index, data, ATTO_PAGE_SIZE)) {
      ok = false;
      spin_lock(&page_cache_lock);
      if (entry->refs > 0)
        entry->refs--;
      cache->stats.writeback_errors++;
      spin_unlock(&page_cache_lock);
      continue;
    }

    spin_lock(&page_cache_lock);
    if (entry->refs > 0)
      entry->refs--;
    if (entry->valid && entry->owner == owner && entry->index == page_index &&
        entry->dirty && entry->dirty_seq == dirty_seq) {
      entry->dirty = false;
      if (cache->stats.dirty > 0)
        cache->stats.dirty--;
      cache->stats.flushes++;
      cache->stats.writebacks++;
    }
    spin_unlock(&page_cache_lock);
  }
  return ok;
}

bool page_cache_flush_owner(struct page_cache *cache, const void *owner,
                            bool (*write)(void *context, const void *owner,
                                          uint64_t index, void *data,
                                          size_t size),
                            void *context) {
  size_t index;
  bool ok = true;

  if (cache == NULL || owner == NULL || write == NULL)
    return false;

  for (index = 0; index < cache->capacity; index++) {
    struct page_cache_page *entry;
    uint64_t page_index;
    uint32_t dirty_seq;
    void *data;

    spin_lock(&page_cache_lock);
    entry = &cache->entries[index];
    if (!entry->valid || !entry->dirty || entry->owner != owner) {
      spin_unlock(&page_cache_lock);
      continue;
    }
    entry->refs++;
    page_index = entry->index;
    dirty_seq = entry->dirty_seq;
    data = cache->ops->map(cache->context, entry->phys);
    spin_unlock(&page_cache_lock);

    if (data == NULL ||
        !write(context, owner, page_index, data, ATTO_PAGE_SIZE)) {
      ok = false;
      spin_lock(&page_cache_lock);
      if (entry->refs > 0)
        entry->refs--;
      cache->stats.writeback_errors++;
      spin_unlock(&page_cache_lock);
      continue;
    }

    spin_lock(&page_cache_lock);
    if (entry->refs > 0)
      entry->refs--;
    if (entry->valid && entry->owner == owner && entry->index == page_index &&
        entry->dirty && entry->dirty_seq == dirty_seq) {
      entry->dirty = false;
      if (cache->stats.dirty > 0)
        cache->stats.dirty--;
      cache->stats.flushes++;
      cache->stats.writebacks++;
    }
    spin_unlock(&page_cache_lock);
  }
  return ok;
}

uint64_t page_cache_phys(const struct page_cache_page *page) {
  return page != NULL ? page->phys : 0;
}

void *page_cache_map(struct page_cache *cache,
                     const struct page_cache_page *page) {
  if (cache == NULL || page == NULL || page->phys == 0)
    return NULL;
  return cache->ops->map(cache->context, page->phys);
}

size_t page_cache_count(struct page_cache *cache) {
  size_t count;

  if (cache == NULL)
    return 0;
  spin_lock(&page_cache_lock);
  count = cache->count;
  spin_unlock(&page_cache_lock);
  return count;
}

void page_cache_get_stats(struct page_cache *cache,
                          struct page_cache_stats *stats) {
  if (cache == NULL || stats == NULL)
    return;
  spin_lock(&page_cache_lock);
  *stats = cache->stats;
  spin_unlock(&page_cache_lock);
}
