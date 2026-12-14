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
#include <atto/sched.h>
#include <atto/vfs.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define PAGE_CACHE_ENTRIES 2048
#define PAGE_CACHE_BUCKETS 4096
#define PAGE_CACHE_WRITEBACK_TICKS 50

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

static bool kernel_writeback(void *context, const void *owner, uint64_t index,
                             void *data, size_t size) {
  const struct vfs_node *node = (const struct vfs_node *)owner;
  uint64_t file_size;
  size_t valid;

  (void)context;
  if (node == NULL || node->ops == NULL || node->ops->writepage == NULL)
    return false;
  file_size = (uint64_t)node->size;
  if (index * ATTO_PAGE_SIZE >= file_size)
    return true;
  valid = ATTO_PAGE_SIZE;
  if (file_size - index * ATTO_PAGE_SIZE < valid)
    valid = (size_t)(file_size - index * ATTO_PAGE_SIZE);
  if (valid > size)
    valid = size;
  return node->ops->writepage((struct vfs_node *)node, index, data, valid) >= 0;
}

static void writeback_worker(void *arg) {
  (void)arg;

  for (;;) {
    (void)sched_sleep_until(sched_ticks() + PAGE_CACHE_WRITEBACK_TICKS);
    (void)page_cache_kernel_sync();
  }
}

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

  page_cache_set_writeback(&kernel_cache, kernel_writeback, NULL);
  kernel_ready = true;
  printk("atto: page cache %u entries, %u buckets\n",
         (unsigned int)PAGE_CACHE_ENTRIES, (unsigned int)PAGE_CACHE_BUCKETS);
  return true;
}

struct page_cache *page_cache_kernel(void) {
  return kernel_ready ? &kernel_cache : NULL;
}

bool page_cache_kernel_sync(void) {
  if (!kernel_ready)
    return true;
  return page_cache_flush(&kernel_cache, kernel_writeback, NULL);
}

bool page_cache_kernel_sync_owner(const void *owner) {
  if (!kernel_ready)
    return true;
  return page_cache_flush_owner(&kernel_cache, owner, kernel_writeback, NULL);
}

void page_cache_kernel_start_writeback(void) {
  struct task *thread;

  if (!kernel_ready)
    return;
  thread = task_create("pcache-wb", writeback_worker, NULL, 0);
  if (thread == NULL)
    printk("atto: page cache writeback worker not started\n");
}
