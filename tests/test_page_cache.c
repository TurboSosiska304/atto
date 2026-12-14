/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/page_cache.h>

#include "test.h"

#include <assert.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define TEST_CAPACITY 4
#define TEST_BUCKETS 8

struct fake_page {
  uint8_t data[4096];
};

static int fake_frees;
static int fake_writes;
static uint8_t fake_written[4096];

static void *fake_map(void *context, uint64_t phys) {
  (void)context;
  return (void *)(uintptr_t)phys;
}

static void fake_free(void *context, uint64_t phys) {
  (void)context;
  fake_frees++;
  free((void *)(uintptr_t)phys);
}

static uint64_t fake_alloc(void *context) {
  (void)context;
  struct fake_page *page = malloc(sizeof(*page));

  if (page == NULL)
    return 0;
  memset(page, 0, sizeof(*page));
  return (uint64_t)(uintptr_t)page;
}

static bool fake_write(void *context, const void *owner, uint64_t index,
                       void *data, size_t size) {
  (void)context;
  (void)owner;
  (void)index;
  fake_writes++;
  memcpy(fake_written, data, size);
  return true;
}

static const struct page_cache_ops fake_ops = {
    .alloc = fake_alloc,
    .map = fake_map,
    .free = fake_free,
};

static void teardown(struct page_cache *cache) {
  size_t i;

  for (i = 0; i < cache->capacity; i++) {
    struct page_cache_page *page = &cache->entries[i];

    if (!page->valid || page->phys == 0)
      continue;
    fake_free(NULL, page->phys);
    page->valid = false;
    page->phys = 0;
  }
}

static void setup(struct page_cache *cache, struct page_cache_page *entries,
                  int *buckets) {
  fake_frees = 0;
  fake_writes = 0;
  memset(fake_written, 0, sizeof(fake_written));
  TEST_ASSERT(page_cache_init(cache, entries, TEST_CAPACITY, buckets,
                              TEST_BUCKETS, &fake_ops, NULL));
}

static uint64_t insert(struct page_cache *cache, const void *owner,
                       uint64_t index, bool dirty) {
  bool inserted = false;
  struct page_cache_page *page;
  uint64_t phys = fake_alloc(NULL);

  assert(phys != 0);
  page = page_cache_insert(cache, owner, index, phys, dirty, &inserted);
  assert(page != NULL);
  assert(inserted);
  page_cache_put(cache, page);
  return phys;
}

void test_page_cache_init(void) {
  struct page_cache cache;
  struct page_cache_page entries[TEST_CAPACITY];
  int buckets[TEST_BUCKETS];

  TEST_ASSERT(!page_cache_init(NULL, entries, TEST_CAPACITY, buckets,
                               TEST_BUCKETS, &fake_ops, NULL));
  TEST_ASSERT(!page_cache_init(&cache, NULL, TEST_CAPACITY, buckets,
                               TEST_BUCKETS, &fake_ops, NULL));
  TEST_ASSERT(!page_cache_init(&cache, entries, 0, buckets, TEST_BUCKETS,
                               &fake_ops, NULL));
  TEST_ASSERT(page_cache_init(&cache, entries, TEST_CAPACITY, buckets,
                              TEST_BUCKETS, &fake_ops, NULL));
  teardown(&cache);
}

void test_page_cache_hit_miss(void) {
  struct page_cache cache;
  struct page_cache_page entries[TEST_CAPACITY];
  int buckets[TEST_BUCKETS];
  struct page_cache_page *page;
  struct page_cache_stats stats;
  int owner = 1;
  uint64_t phys;

  setup(&cache, entries, buckets);
  TEST_ASSERT(page_cache_lookup(&cache, &owner, 0) == NULL);
  phys = insert(&cache, &owner, 0, false);

  page = page_cache_lookup(&cache, &owner, 0);
  TEST_ASSERT(page != NULL);
  TEST_ASSERT_EQ_UINT(1, page->refs);
  TEST_ASSERT_EQ_UINT(phys, page_cache_phys(page));
  page_cache_put(&cache, page);

  page_cache_get_stats(&cache, &stats);
  TEST_ASSERT_EQ_UINT(1, stats.hits);
  TEST_ASSERT_EQ_UINT(1, stats.misses);
  TEST_ASSERT_EQ_UINT(1, stats.insertions);
  teardown(&cache);
}

void test_page_cache_eviction_lru(void) {
  struct page_cache cache;
  struct page_cache_page entries[TEST_CAPACITY];
  int buckets[TEST_BUCKETS];
  int owner = 2;
  struct page_cache_page *page;

  setup(&cache, entries, buckets);
  insert(&cache, &owner, 0, false);
  insert(&cache, &owner, 1, false);
  insert(&cache, &owner, 2, false);
  insert(&cache, &owner, 3, false);

  /* Touch page 0 so page 1 becomes the least recently used. */
  page = page_cache_lookup(&cache, &owner, 0);
  TEST_ASSERT(page != NULL);
  page_cache_put(&cache, page);

  insert(&cache, &owner, 4, false);
  TEST_ASSERT_EQ_UINT(1, fake_frees);
  TEST_ASSERT(page_cache_lookup(&cache, &owner, 1) == NULL);
  TEST_ASSERT(page_cache_lookup(&cache, &owner, 0) != NULL);
  teardown(&cache);
}

void test_page_cache_dirty_not_evicted(void) {
  struct page_cache cache;
  struct page_cache_page entries[TEST_CAPACITY];
  int buckets[TEST_BUCKETS];
  int owner = 3;

  setup(&cache, entries, buckets);
  insert(&cache, &owner, 0, true);
  insert(&cache, &owner, 1, false);
  insert(&cache, &owner, 2, false);
  insert(&cache, &owner, 3, false);

  insert(&cache, &owner, 4, false);
  /* Page 0 is dirty and pinned nowhere, but must survive; page 1 goes. */
  TEST_ASSERT(page_cache_lookup(&cache, &owner, 0) != NULL);
  TEST_ASSERT(page_cache_lookup(&cache, &owner, 1) == NULL);
  teardown(&cache);
}

void test_page_cache_flush(void) {
  struct page_cache cache;
  struct page_cache_page entries[TEST_CAPACITY];
  int buckets[TEST_BUCKETS];
  int owner = 4;
  struct page_cache_page *page;
  struct page_cache_stats stats;

  setup(&cache, entries, buckets);
  insert(&cache, &owner, 0, true);
  page = page_cache_lookup(&cache, &owner, 0);
  TEST_ASSERT(page != NULL);
  memset(page_cache_map(&cache, page), 0xab, 4096);
  page_cache_put(&cache, page);

  TEST_ASSERT(page_cache_flush(&cache, fake_write, NULL));
  TEST_ASSERT_EQ_UINT(1, fake_writes);
  TEST_ASSERT_EQ_UINT(0xab, fake_written[0]);
  page_cache_get_stats(&cache, &stats);
  TEST_ASSERT_EQ_UINT(1, stats.flushes);

  TEST_ASSERT(page_cache_flush(&cache, fake_write, NULL));
  TEST_ASSERT_EQ_UINT(1, fake_writes);
  teardown(&cache);
}

void test_page_cache_invalidate(void) {
  struct page_cache cache;
  struct page_cache_page entries[TEST_CAPACITY];
  int buckets[TEST_BUCKETS];
  int owner = 5;
  struct page_cache_page *page;

  setup(&cache, entries, buckets);
  insert(&cache, &owner, 0, false);
  page = page_cache_lookup(&cache, &owner, 0);
  TEST_ASSERT(page != NULL);
  TEST_ASSERT(!page_cache_invalidate(&cache, &owner, 0));
  page_cache_put(&cache, page);
  TEST_ASSERT(page_cache_invalidate(&cache, &owner, 0));
  TEST_ASSERT_EQ_UINT(1, fake_frees);
  TEST_ASSERT(page_cache_lookup(&cache, &owner, 0) == NULL);
  teardown(&cache);
}

void test_page_cache_invalidate_owner(void) {
  struct page_cache cache;
  struct page_cache_page entries[TEST_CAPACITY];
  int buckets[TEST_BUCKETS];
  int first = 6;
  int second = 7;

  setup(&cache, entries, buckets);
  insert(&cache, &first, 0, false);
  insert(&cache, &first, 1, false);
  insert(&cache, &second, 0, false);

  TEST_ASSERT_EQ_UINT(2, page_cache_invalidate_owner(&cache, &first));
  TEST_ASSERT(page_cache_lookup(&cache, &first, 0) == NULL);
  TEST_ASSERT(page_cache_lookup(&cache, &second, 0) != NULL);
  teardown(&cache);
}

void test_page_cache_invalidate_dirty(void) {
  struct page_cache cache;
  struct page_cache_page entries[TEST_CAPACITY];
  int buckets[TEST_BUCKETS];
  int owner = 9;
  struct page_cache_page *page;

  setup(&cache, entries, buckets);
  insert(&cache, &owner, 0, true);
  page = page_cache_lookup(&cache, &owner, 0);
  TEST_ASSERT(page != NULL);
  page_cache_put(&cache, page);
  TEST_ASSERT(!page_cache_invalidate(&cache, &owner, 0));
  TEST_ASSERT_EQ_UINT(0, page_cache_invalidate_owner(&cache, &owner));
  TEST_ASSERT(page_cache_flush(&cache, fake_write, NULL));
  TEST_ASSERT(page_cache_invalidate(&cache, &owner, 0));
  teardown(&cache);
}

static int fake_load(void *context, const void *owner, uint64_t index,
                     void *page) {
  int *calls = context;

  (void)owner;
  (*calls)++;
  memset(page, (int)(index + 1), 4096);
  return 0;
}

static int fake_load_fail(void *context, const void *owner, uint64_t index,
                          void *page) {
  (void)context;
  (void)owner;
  (void)index;
  (void)page;
  return -5;
}

void test_page_cache_get_page(void) {
  struct page_cache cache;
  struct page_cache_page entries[TEST_CAPACITY];
  int buckets[TEST_BUCKETS];
  int owner = 10;
  int calls = 0;
  int error = 0;
  struct page_cache_page *page;
  uint8_t *data;

  setup(&cache, entries, buckets);
  page = page_cache_get_page(&cache, &owner, 3, fake_load, &calls, &error);
  TEST_ASSERT(page != NULL);
  TEST_ASSERT_EQ_INT(0, error);
  TEST_ASSERT_EQ_INT(1, calls);
  data = page_cache_map(&cache, page);
  TEST_ASSERT(data != NULL);
  TEST_ASSERT_EQ_UINT(4, data[0]);
  page_cache_put(&cache, page);

  page = page_cache_get_page(&cache, &owner, 3, fake_load, &calls, &error);
  TEST_ASSERT(page != NULL);
  TEST_ASSERT_EQ_INT(1, calls);
  page_cache_put(&cache, page);

  page = page_cache_get_page(&cache, &owner, 4, fake_load_fail, NULL, &error);
  TEST_ASSERT(page == NULL);
  TEST_ASSERT_EQ_INT(-5, error);
  TEST_ASSERT_EQ_UINT(1, fake_frees);
  teardown(&cache);
}

void test_page_cache_duplicate_insert(void) {
  struct page_cache cache;
  struct page_cache_page entries[TEST_CAPACITY];
  int buckets[TEST_BUCKETS];
  int owner = 8;
  uint64_t first = fake_alloc(NULL);
  uint64_t second = fake_alloc(NULL);
  struct page_cache_page *page;
  bool inserted = true;

  setup(&cache, entries, buckets);
  page = page_cache_insert(&cache, &owner, 0, first, false, &inserted);
  TEST_ASSERT(page != NULL);
  TEST_ASSERT(inserted);
  page_cache_put(&cache, page);

  inserted = true;
  page = page_cache_insert(&cache, &owner, 0, second, false, &inserted);
  TEST_ASSERT(page != NULL);
  TEST_ASSERT(!inserted);
  TEST_ASSERT_EQ_UINT(first, page_cache_phys(page));
  page_cache_put(&cache, page);
  free((void *)(uintptr_t)second);
  teardown(&cache);
}

static int fake_load_seq(void *context, const void *owner, uint64_t index,
                         void *page) {
  int *calls = context;

  (void)owner;
  (*calls)++;
  memset(page, (int)(index + 1), 4096);
  return 0;
}

void test_page_cache_readahead(void) {
  struct page_cache cache;
  struct page_cache_page entries[8];
  int buckets[8];
  int owner = 11;
  int calls = 0;
  struct page_cache_readahead ra = {0};
  struct page_cache_page *page;
  struct page_cache_stats stats;
  uint8_t *data;

  fake_frees = 0;
  fake_writes = 0;
  memset(fake_written, 0, sizeof(fake_written));
  TEST_ASSERT(page_cache_init(&cache, entries, 8, buckets, 8, &fake_ops, NULL));

  page = page_cache_get_page(&cache, &owner, 0, fake_load_seq, &calls, NULL);
  TEST_ASSERT(page != NULL);
  page_cache_put(&cache, page);
  TEST_ASSERT_EQ_INT(1, calls);

  page_cache_readahead(&cache, &owner, 0, 4, &ra, fake_load_seq, &calls);
  TEST_ASSERT_EQ_INT(1, calls);

  page_cache_readahead(&cache, &owner, 1, 4, &ra, fake_load_seq, &calls);
  TEST_ASSERT_EQ_INT(2, calls);

  page = page_cache_lookup(&cache, &owner, 2);
  TEST_ASSERT(page != NULL);
  data = page_cache_map(&cache, page);
  TEST_ASSERT(data != NULL);
  TEST_ASSERT_EQ_UINT(3, data[0]);
  page_cache_put(&cache, page);

  page_cache_readahead(&cache, &owner, 2, 4, &ra, fake_load_seq, &calls);
  TEST_ASSERT_EQ_INT(4, calls);

  page = page_cache_lookup(&cache, &owner, 3);
  TEST_ASSERT(page != NULL);
  page_cache_put(&cache, page);

  page_cache_get_stats(&cache, &stats);
  TEST_ASSERT(stats.readahead >= 3);

  /* EOF: do not read beyond file_pages. */
  page_cache_readahead(&cache, &owner, 3, 4, &ra, fake_load_seq, &calls);
  TEST_ASSERT_EQ_INT(4, calls);

  /* Non-sequential resets window. */
  page_cache_readahead(&cache, &owner, 0, 4, &ra, fake_load_seq, &calls);
  TEST_ASSERT_EQ_INT(4, calls);
}
