/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/boot.h>
#include <atto/dma.h>
#include <atto/phys.h>
#include <atto/printk.h>
#include <atto/spinlock.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define PHYS_LOW_MEMORY_LIMIT 0x100000ULL

struct free_block {
  struct free_block *next;
};

static struct free_block *free_lists[ATTO_MAX_ORDER];
static uint64_t hhdm_offset;
static uint64_t region_start;
static uint64_t region_end;
static bool is_initialized;
static struct spinlock phys_lock = SPINLOCK_INIT("phys");

static uint64_t align_up(uint64_t value, uint64_t alignment) {
  return (value + alignment - 1) & ~(alignment - 1);
}

static uint64_t align_down(uint64_t value, uint64_t alignment) {
  return value & ~(alignment - 1);
}

static uint64_t order_size(unsigned int order) {
  return ATTO_PAGE_SIZE << order;
}

static void push_block(struct free_block *block, unsigned int order) {
  block->next = free_lists[order];
  free_lists[order] = block;
}

static struct free_block *pop_block(unsigned int order) {
  struct free_block *block = free_lists[order];

  if (block != NULL)
    free_lists[order] = block->next;

  return block;
}

static bool remove_block(struct free_block *target, unsigned int order) {
  struct free_block **link = &free_lists[order];

  while (*link != NULL) {
    if (*link == target) {
      *link = target->next;
      return true;
    }
    link = &(*link)->next;
  }

  return false;
}

static unsigned int order_for_count(uint64_t count) {
  unsigned int order = 0;
  uint64_t pages = 1;

  if (count == 0)
    return ATTO_MAX_ORDER;

  while (pages < count) {
    if (order + 1 >= ATTO_MAX_ORDER)
      return ATTO_MAX_ORDER;

    pages <<= 1;
    order++;
  }

  return order;
}

uint64_t phys_total_usable(const struct boot_info *info) {
  uint64_t total = 0;
  uint64_t index;

  if (info->memmap == NULL)
    return 0;

  for (index = 0; index < info->memmap_entries; index++) {
    const struct boot_memory_entry *entry = &info->memmap[index];

    if (entry->type != BOOT_MEMORY_USABLE || entry->length == 0)
      continue;

    if (UINT64_MAX - total < entry->length)
      return UINT64_MAX;

    total += entry->length;
  }

  return total;
}

static void phys_log_memmap(const struct boot_info *info) {
  uint64_t index;
  uint32_t printed = 0;

  if (info == NULL || info->memmap == NULL)
    return;

  printk("atto: phys memmap entries=%u\n", (unsigned int)info->memmap_entries);
  for (index = 0; index < info->memmap_entries && printed < 24; index++) {
    const struct boot_memory_entry *entry = &info->memmap[index];

    if (entry->type != BOOT_MEMORY_USABLE || entry->length == 0)
      continue;
    printk("atto: phys usable[%u] base=0x%lx end=0x%lx size=0x%lx\n",
           (unsigned int)printed, (unsigned long)entry->base,
           (unsigned long)(entry->base + entry->length),
           (unsigned long)entry->length);
    printed++;
  }
  if (index < info->memmap_entries && printed >= 24)
    printk("atto: phys usable ranges truncated after %u entries\n",
           (unsigned int)printed);
}

static void phys_probe_low_dma(void) {
  uint64_t phys = 0;
  void *p = dma_alloc_below(1024 * 1024, 0x100000000ULL, &phys);

  if (p == NULL) {
    printk("atto: phys dma32 probe: no memory below 4 GiB\n");
    return;
  }
  printk("atto: phys dma32 probe: ok phys=0x%lx size=0x100000\n",
         (unsigned long)phys);
  dma_free(p, 1024 * 1024);
}

bool phys_alloc_init(const struct boot_info *info) {
  uint64_t best_base = 0;
  uint64_t best_size = 0;
  uint64_t index;

  if (!info->hhdm_available || info->memmap == NULL)
    return false;

  hhdm_offset = info->hhdm_offset;
  region_start = 0;
  region_end = 0;
  is_initialized = false;

  for (index = 0; index < ATTO_MAX_ORDER; index++)
    free_lists[index] = NULL;

  for (index = 0; index < info->memmap_entries; index++) {
    const struct boot_memory_entry *entry = &info->memmap[index];
    uint64_t base;
    uint64_t end;
    uint64_t size;

    if (entry->type != BOOT_MEMORY_USABLE || entry->length == 0)
      continue;

    if (entry->base + entry->length < entry->base)
      continue;

    base = align_up(entry->base, ATTO_PAGE_SIZE);
    end = align_down(entry->base + entry->length, ATTO_PAGE_SIZE);

    if (base < PHYS_LOW_MEMORY_LIMIT)
      base = align_up(PHYS_LOW_MEMORY_LIMIT, ATTO_PAGE_SIZE);

    if (end <= base)
      continue;

    size = end - base;
    if (size > best_size) {
      best_base = base;
      best_size = size;
    }
  }

  if (best_size < ATTO_PAGE_SIZE)
    return false;

  region_start = best_base;
  region_end = best_base + best_size;

  {
    uint64_t base = region_start;

    while (base < region_end) {
      unsigned int order = ATTO_MAX_ORDER - 1;
      uint64_t size;

      while (order > 0) {
        size = order_size(order);
        if ((base & (size - 1)) == 0 && size <= region_end - base)
          break;
        order--;
      }

      size = order_size(order);
      push_block(phys_to_virt(base), order);
      base += size;
    }
  }

  is_initialized = true;

  phys_log_memmap(info);
  printk("atto: buddy region=%p..%p\n", (void *)region_start,
         (void *)region_end);
#ifdef CONFIG_ATTO_DEBUG_MM
  for (index = 0; index < ATTO_MAX_ORDER; index++) {
    if (free_lists[index] != NULL)
      printk("atto: free[%u] first=%p\n", (unsigned int)index,
             (void *)virt_to_phys(free_lists[index]));
  }
#endif
  phys_probe_low_dma();

  return true;
}

static uint64_t phys_alloc_order_locked(unsigned int order) {
  struct free_block *block;
  uint64_t page;
  unsigned int current;

  for (current = order; current < ATTO_MAX_ORDER; current++) {
    block = pop_block(current);
    if (block != NULL)
      break;
  }

  if (block == NULL)
    return 0;

  while (current > order) {
    current--;
    push_block((struct free_block *)((uintptr_t)block + order_size(current)),
               current);
  }

  page = virt_to_phys(block);
  return page;
}

uint64_t phys_alloc_order(unsigned int order) {
  uint64_t page;
  uint64_t flags;

  if (!is_initialized || order >= ATTO_MAX_ORDER)
    return 0;

  flags = spin_lock_irqsave(&phys_lock);
  page = phys_alloc_order_locked(order);
  spin_unlock_irqrestore(&phys_lock, flags);
  return page;
}

uint64_t phys_alloc_order_below(unsigned int order, uint64_t max_phys) {
  uint64_t page;
  uint64_t rejected[64];
  size_t rejected_count = 0;
  size_t i;
  uint64_t flags;
  uint64_t size;

  if (!is_initialized || order >= ATTO_MAX_ORDER)
    return 0;

  size = order_size(order);
  if (max_phys == 0 || max_phys < size)
    return 0;

  flags = spin_lock_irqsave(&phys_lock);
  for (;;) {
    page = phys_alloc_order_locked(order);
    if (page == 0)
      break;
    if (page + size <= max_phys)
      break;
    if (rejected_count < (sizeof(rejected) / sizeof(rejected[0]))) {
      rejected[rejected_count++] = page;
    } else {
      /*
       * Too many high allocations to remember; restore and fail cleanly.
       * This is a boot-time safety bound, not a general allocator.
       */
      struct free_block *block = phys_to_virt(page);

      push_block(block, order);
      page = 0;
      break;
    }
  }

  for (i = 0; i < rejected_count; i++) {
    struct free_block *block = phys_to_virt(rejected[i]);

    push_block(block, order);
  }
  spin_unlock_irqrestore(&phys_lock, flags);
  return page;
}

void phys_free_order(uint64_t page, unsigned int order) {
  struct free_block *block;
  uint64_t block_size;
  uint64_t flags;

  if (!is_initialized || order >= ATTO_MAX_ORDER)
    return;

  block_size = order_size(order);
  if (page < region_start || page + block_size > region_end)
    return;
  if ((page & (block_size - 1)) != 0)
    return;

  flags = spin_lock_irqsave(&phys_lock);
  while (order + 1 < ATTO_MAX_ORDER) {
    uint64_t buddy = page ^ block_size;
    uint64_t buddy_size = order_size(order);

    if (buddy < region_start || buddy + buddy_size > region_end)
      break;

    if (!remove_block(phys_to_virt(buddy), order))
      break;

    if (buddy < page)
      page = buddy;

    order++;
    block_size <<= 1;
  }

  block = phys_to_virt(page);
  push_block(block, order);
  spin_unlock_irqrestore(&phys_lock, flags);
}

uint64_t phys_alloc_page(void) {
  return phys_alloc_order(0);
}

void phys_free_page(uint64_t page) {
  phys_free_order(page, 0);
}

uint64_t phys_alloc_pages(uint64_t count) {
  unsigned int order = order_for_count(count);

  if (order >= ATTO_MAX_ORDER)
    return 0;

  return phys_alloc_order(order);
}

void phys_free_pages(uint64_t page, uint64_t count) {
  unsigned int order = order_for_count(count);

  if (order < ATTO_MAX_ORDER)
    phys_free_order(page, order);
}

void *phys_to_virt(uint64_t address) {
  return (void *)(uintptr_t)(address + hhdm_offset);
}

uint64_t virt_to_phys(const void *address) {
  return (uint64_t)(uintptr_t)address - hhdm_offset;
}
