/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

/*
 * Kernel glue for the generic page cache.
 *
 * The core takes caller-owned metadata arrays and map/free callbacks so it
 * can run in host tests. Here the arrays come from the physical allocator and
 * the callbacks use the direct map and the page allocator.
 */

#include <atto/page_cache.h>
#include <atto/phys.h>
#include <atto/printk.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define PAGE_CACHE_ENTRIES 2048
#define PAGE_CACHE_BUCKETS 4096

static struct page_cache kernel_cache;
static struct page_cache_page *kernel_entries;
static int *kernel_buckets;
static uint64_t kernel_phys;
static bool kernel_ready;

static uint64_t kernel_alloc(void *context) {
  (void)context;
  return phys_alloc_page();
}

static void *kernel_map(void *context, uint64_t phys) {
  (void)context;
  return phys_to_virt(phys);
}

static void kernel_free(void *context, uint64_t phys) {
  (void)context;
  phys_free_page(phys);
}

static const struct page_cache_ops kernel_ops = {
    .alloc = kernel_alloc,
    .map = kernel_map,
    .free = kernel_free,
};

bool page_cache_kernel_init(void) {
  size_t entry_bytes = PAGE_CACHE_ENTRIES * sizeof(struct page_cache_page);
  size_t bucket_bytes = PAGE_CACHE_BUCKETS * sizeof(int);
  size_t total = entry_bytes + bucket_bytes;
  size_t pages = (total + ATTO_PAGE_SIZE - 1) / ATTO_PAGE_SIZE;
  uint8_t *memory;

  if (kernel_ready)
    return true;

  kernel_phys = phys_alloc_pages(pages);
  if (kernel_phys == 0)
    return false;

  memory = phys_to_virt(kernel_phys);
  kernel_entries = (struct page_cache_page *)memory;
  kernel_buckets = (int *)(memory + entry_bytes);

  if (!page_cache_init(&kernel_cache, kernel_entries, PAGE_CACHE_ENTRIES,
                       kernel_buckets, PAGE_CACHE_BUCKETS, &kernel_ops, NULL)) {
    phys_free_pages(kernel_phys, pages);
    kernel_phys = 0;
    return false;
  }

  kernel_ready = true;
  printk("atto: page cache %u entries, %u buckets\n",
         (unsigned int)PAGE_CACHE_ENTRIES, (unsigned int)PAGE_CACHE_BUCKETS);
  return true;
}

struct page_cache *page_cache_kernel(void) {
  return kernel_ready ? &kernel_cache : NULL;
}
