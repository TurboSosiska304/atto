/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define PAGE_CACHE_NO_ENTRY ((int)-1)

/**
 * A page cache entry.
 *
 * Entries live in an array owned by the caller, so the cache never allocates
 * metadata and can be exercised on the host. A cache owns the physical page
 * attached to an entry and frees it through page_cache_ops.free, but it does
 * not allocate pages: the filesystem fills a page and inserts it.
 *
 * \c refs counts pins. Only an entry with refs == 0 may be evicted, and only
 * a clean one; dirty pages stay until page_cache_flush() writes them back.
 */
struct page_cache_page {
  const void *owner;
  uint64_t index;
  uint64_t phys;
  uint32_t refs;
  uint32_t dirty_seq;
  bool valid;
  bool dirty;
  int hash_next;
  int free_next;
  int lru_prev;
  int lru_next;
};

struct page_cache;

/** Page operations the cache needs from the platform or the test. */
struct page_cache_ops {
  /** Allocate one physical page, or 0 on failure. */
  uint64_t (*alloc)(void *context);
  /** Map a physical page into kernel address space. */
  void *(*map)(void *context, uint64_t phys);
  /** Release a physical page owned by the cache. */
  void (*free)(void *context, uint64_t phys);
};

struct page_cache_stats {
  uint64_t hits;
  uint64_t misses;
  uint64_t insertions;
  uint64_t evictions;
  uint64_t flushes;
  uint64_t readahead;
  uint64_t writebacks;
  uint64_t writeback_errors;
  uint64_t dirty;
};

struct page_cache_readahead {
  uint64_t last_page;
  uint32_t window;
  bool valid;
};

#define PAGE_CACHE_RA_MAX 4

typedef bool (*page_cache_write_fn)(void *context, const void *owner,
                                    uint64_t index, void *data, size_t size);

struct page_cache {
  struct page_cache_page *entries;
  size_t capacity;
  int *buckets;
  size_t bucket_count;
  const struct page_cache_ops *ops;
  void *context;
  int free_head;
  int lru_head;
  int lru_tail;
  size_t count;
  struct page_cache_stats stats;
  page_cache_write_fn writeback;
  void *writeback_context;
};

/**
 * Initialise a cache over caller-owned arrays.
 *
 * \param cache storage for the cache state
 * \param entries array of \p capacity entries
 * \param buckets array of bucket indices, initialised by this call
 * \param bucket_count number of hash buckets, at least 1
 * \param ops map/free callbacks, both required
 * \param context opaque pointer passed to the callbacks
 * \returns false when an argument is invalid
 */
bool page_cache_init(struct page_cache *cache, struct page_cache_page *entries,
                     size_t capacity, int *buckets, size_t bucket_count,
                     const struct page_cache_ops *ops, void *context);

void page_cache_set_writeback(struct page_cache *cache,
                              page_cache_write_fn write, void *context);

/**
 * Find a page and pin it.
 *
 * A hit moves the entry to the most-recently-used end of the LRU list.
 *
 * \returns the pinned page, or NULL on a miss
 */
struct page_cache_page *page_cache_lookup(struct page_cache *cache,
                                          const void *owner, uint64_t index);

/**
 * Return a pinned page, loading it on a miss.
 *
 * \p load receives the mapped page and must fill it completely; a negative
 * return aborts the operation. On success \p error is set to 0.
 */
struct page_cache_page *page_cache_get_page(
    struct page_cache *cache, const void *owner, uint64_t index,
    int (*load)(void *context, const void *owner, uint64_t index, void *page),
    void *context, int *error);

/**
 * Insert a loaded page.
 *
 * On success the page is pinned once. If the key is already present the
 * existing page is pinned and \p inserted is set to false; the caller still
 * owns \p phys and must free it. When the cache is full, a clean unpinned
 * page is evicted; if there is none the insert fails.
 */
struct page_cache_page *page_cache_insert(struct page_cache *cache,
                                          const void *owner, uint64_t index,
                                          uint64_t phys, bool dirty,
                                          bool *inserted);

/** Drop a pin. The entry becomes evictable when the last pin goes away. */
void page_cache_put(struct page_cache *cache, struct page_cache_page *page);

/** Mark a pinned page dirty. */
void page_cache_mark_dirty(struct page_cache *cache,
                           struct page_cache_page *page);

/** Remove an unpinned page and free its physical page. */
bool page_cache_invalidate(struct page_cache *cache, const void *owner,
                           uint64_t index);

/** Remove every unpinned page of \p owner. \returns the number removed. */
size_t page_cache_invalidate_owner(struct page_cache *cache, const void *owner);

/** Remove every unpinned page of \p owner, including dirty pages. */
size_t page_cache_drop_owner(struct page_cache *cache, const void *owner);

/**
 * Remove unpinned pages of \p owner with index >= \p first_page.
 *
 * Dirty pages in the range are discarded. Used when a file is truncated.
 */
size_t page_cache_drop_owner_from(struct page_cache *cache, const void *owner,
                                  uint64_t first_page);

/**
 * Write back dirty pages.
 *
 * The callback runs without the cache lock and receives the mapped page.
 * \returns false if a callback failed; the page stays dirty in that case.
 */
bool page_cache_flush(struct page_cache *cache,
                      bool (*write)(void *context, const void *owner,
                                    uint64_t index, void *data, size_t size),
                      void *context);

/**
 * Write back dirty pages belonging to \p owner.
 *
 * \returns false if a callback failed; the page stays dirty in that case.
 */
bool page_cache_flush_owner(struct page_cache *cache, const void *owner,
                            bool (*write)(void *context, const void *owner,
                                          uint64_t index, void *data,
                                          size_t size),
                            void *context);

/** Physical address of a pinned page. */
uint64_t page_cache_phys(const struct page_cache_page *page);

/** Map a pinned page through the cache callbacks. */
void *page_cache_map(struct page_cache *cache,
                     const struct page_cache_page *page);

/** Number of pages currently cached. */
size_t page_cache_count(struct page_cache *cache);

/** Snapshot the counters. */
void page_cache_get_stats(struct page_cache *cache,
                          struct page_cache_stats *stats);

void page_cache_readahead(struct page_cache *cache, const void *owner,
                          uint64_t page_index, uint64_t file_pages,
                          struct page_cache_readahead *state,
                          int (*load)(void *context, const void *owner,
                                      uint64_t index, void *page),
                          void *context);

/**
 * Initialise the kernel's global cache.
 *
 * Allocates the entry and bucket arrays from physical pages and wires the
 * map/free callbacks to the direct map and the page allocator. Called once
 * from init after the physical allocator is ready.
 */
bool page_cache_kernel_init(void);

/** The global cache, or NULL before page_cache_kernel_init(). */
struct page_cache *page_cache_kernel(void);

/** Flush all dirty pages in the kernel cache. */
bool page_cache_kernel_sync(void);

/** Flush dirty pages belonging to \p owner in the kernel cache. */
bool page_cache_kernel_sync_owner(const void *owner);

/** Start periodic writeback on the kernel workqueue. */
void page_cache_kernel_start_writeback(void);
