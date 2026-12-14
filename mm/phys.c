/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/boot.h>
#include <atto/fault_inject.h>
#include <atto/kasan.h>
#include <atto/phys.h>
#include <atto/printk.h>
#include <atto/spinlock.h>
#include <atto/string.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define PHYS_LOW_MEMORY_LIMIT 0x100000ULL
#define DMA32_LIMIT 0x100000000ULL
#define LOW_DMA_POOL_SIZE (2ULL * 1024ULL * 1024ULL)
#define LOW_DMA_POOL_ALIGN (2ULL * 1024ULL * 1024ULL)

struct free_block {
  struct free_block *next;
};

static struct free_block *free_lists[ATTO_MAX_ORDER];
static uint64_t hhdm_offset;
static uint64_t region_start;
static uint64_t region_end;
static bool is_initialized;
static struct spinlock phys_lock = SPINLOCK_INIT("phys");

static uint64_t low_dma_pool_base;
static uint64_t low_dma_pool_end;
static uint64_t low_dma_pool_next;
static uint64_t low_dma_pool_source_base;
static uint64_t low_dma_pool_source_end;
static bool low_dma_pool_ready;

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
  /* Read-only: report low DMA pool/region without mutating free lists. */
  if (low_dma_pool_ready) {
    printk("atto: phys dma32 probe: lowpool base=0x%lx size=0x%lx\n",
           (unsigned long)low_dma_pool_base,
           (unsigned long)(low_dma_pool_end - low_dma_pool_base));
    return;
  }
  if (region_start < DMA32_LIMIT) {
    printk("atto: phys dma32 probe: buddy region reaches below 4 GiB "
           "(region_start=0x%lx)\n",
           (unsigned long)region_start);
    return;
  }
  printk("atto: phys dma32 probe: no buddy memory below 4 GiB "
         "(region starts at 0x%lx)\n",
         (unsigned long)region_start);
}

static void phys_try_carve_low_dma_pool(const struct boot_info *info) {
  uint64_t best_base = 0;
  uint64_t best_source_base = 0;
  uint64_t best_source_end = 0;
  uint64_t i;

  if (info == NULL || info->memmap == NULL)
    return;

  for (i = 0; i < info->memmap_entries; i++) {
    const struct boot_memory_entry *entry = &info->memmap[i];
    uint64_t start;
    uint64_t end;
    uint64_t candidate;

    if (entry->type != BOOT_MEMORY_USABLE)
      continue;

    start = align_up(entry->base, LOW_DMA_POOL_ALIGN);
    if (start < PHYS_LOW_MEMORY_LIMIT)
      start = align_up(PHYS_LOW_MEMORY_LIMIT, LOW_DMA_POOL_ALIGN);
    end = entry->base + entry->length;
    if (end > DMA32_LIMIT)
      end = DMA32_LIMIT;
    end = align_down(end, ATTO_PAGE_SIZE);
    if (end <= start || end - start < LOW_DMA_POOL_SIZE)
      continue;

    candidate = align_down(end - LOW_DMA_POOL_SIZE, LOW_DMA_POOL_ALIGN);
    if (candidate < start)
      continue;

    /*
     * Prefer highest candidate below 4 GiB inside one USABLE memmap range.
     * Kernel/modules/initramfs are reported as non-USABLE entry types by the
     * bootloader memmap, so this cannot overlap them.
     */
    if (!low_dma_pool_ready || candidate > best_base) {
      best_base = candidate;
      best_source_base = entry->base;
      best_source_end = entry->base + entry->length;
    }
  }

  if (best_source_end == 0) {
    printk("atto: phys lowpool unavailable (no usable <4GiB 2MiB range)\n");
    return;
  }

  low_dma_pool_base = best_base;
  low_dma_pool_end = best_base + LOW_DMA_POOL_SIZE;
  low_dma_pool_next = low_dma_pool_base;
  low_dma_pool_source_base = best_source_base;
  low_dma_pool_source_end = best_source_end;
  low_dma_pool_ready = true;
  printk("atto: phys lowpool base=0x%lx size=0x%lx (from usable range "
         "0x%lx-0x%lx)\n",
         (unsigned long)low_dma_pool_base,
         (unsigned long)(low_dma_pool_end - low_dma_pool_base),
         (unsigned long)low_dma_pool_source_base,
         (unsigned long)low_dma_pool_source_end);
}

bool phys_alloc_init(const struct boot_info *info) {
  uint64_t best_base = 0;
  uint64_t best_size = 0;
  uint64_t index;

  if (info == NULL || !info->hhdm_available || info->memmap == NULL)
    return false;

  hhdm_offset = info->hhdm_offset;
  region_start = 0;
  region_end = 0;
  is_initialized = false;
  for (index = 0; index < ATTO_MAX_ORDER; index++)
    free_lists[index] = NULL;

  phys_log_memmap(info);
  phys_try_carve_low_dma_pool(info);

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
      uint64_t block_end;

      while (order > 0) {
        size = order_size(order);
        if ((base & (size - 1)) == 0 && size <= region_end - base)
          break;
        order--;
      }

      size = order_size(order);
      block_end = base + size;
      if (low_dma_pool_ready &&
          !(block_end <= low_dma_pool_base || base >= low_dma_pool_end)) {
        /* Skip carved low DMA pool; keep it out of buddy free lists. */
        base = block_end;
        continue;
      }
      push_block(phys_to_virt(base), order);
      base += size;
    }
  }

  is_initialized = true;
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

#ifdef CONFIG_ATTO_KASAN
#define KASAN_PAGE_POISON 0xfe
#define KASAN_PAGE_MAGIC 0x5041474546524545ULL /* PAGEFREE */

static void kasan_page_poison(uint64_t page, unsigned int order) {
  uint8_t *p = (uint8_t *)phys_to_virt(page);
  size_t size = (size_t)order_size(order);
  size_t i;
  uint64_t *magic = (uint64_t *)(p + sizeof(uint64_t));

  /* Keep first 8 bytes for free-list linkage; store magic after it. */
  for (i = sizeof(uint64_t) * 2; i < size && i < 256; i++)
    p[i] = KASAN_PAGE_POISON;
  *magic = KASAN_PAGE_MAGIC;
}

static void kasan_page_check_alloc(uint64_t page, unsigned int order) {
  uint8_t *p = (uint8_t *)phys_to_virt(page);
  uint64_t *magic = (uint64_t *)(p + sizeof(uint64_t));
  size_t size = (size_t)order_size(order);
  size_t i;

  (void)order;
  if (*magic != KASAN_PAGE_MAGIC)
    return; /* never freed / not poisoned (e.g. early) */
  for (i = sizeof(uint64_t) * 2; i < size && i < 256; i++) {
    if (p[i] != KASAN_PAGE_POISON) {
      kasan_report("page-use-after-free", (void *)p, (size_t)order_size(order));
      break;
    }
  }
  *magic = 0;
}

static bool kasan_page_check_double_free(uint64_t page) {
  const uint64_t *magic =
      (const uint64_t *)((uint8_t *)phys_to_virt(page) + sizeof(uint64_t));
  if (*magic == KASAN_PAGE_MAGIC) {
    kasan_report("page-double-free", phys_to_virt(page), ATTO_PAGE_SIZE);
    return true;
  }
  return false;
}
#endif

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
#ifdef CONFIG_ATTO_KASAN
  kasan_page_check_alloc(page, order);
#endif
  return page;
}

uint64_t phys_alloc_order(unsigned int order) {
  uint64_t page;
  uint64_t flags;

  if (!is_initialized || order >= ATTO_MAX_ORDER)
    return 0;
  if (fault_inject_should_fail(FAULT_INJECT_PHYS))
    return 0;

  flags = spin_lock_irqsave(&phys_lock);
  page = phys_alloc_order_locked(order);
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
#ifdef CONFIG_ATTO_KASAN
  if (kasan_page_check_double_free(page)) {
    spin_unlock_irqrestore(&phys_lock, flags);
    return;
  }
  kasan_page_poison(page, order);
#endif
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

void phys_stats_get(struct phys_stats *out) {
  uint64_t flags;
  uint64_t free_bytes = 0;
  unsigned int order;

  if (out == NULL)
    return;

  flags = spin_lock_irqsave(&phys_lock);
  for (order = 0; order < ATTO_MAX_ORDER; order++) {
    struct free_block *block;

    for (block = free_lists[order]; block != NULL; block = block->next)
      free_bytes += order_size(order);
  }
  out->total_bytes = region_end > region_start ? region_end - region_start : 0;
  out->free_bytes = free_bytes;
  spin_unlock_irqrestore(&phys_lock, flags);
}

void *phys_to_virt(uint64_t address) {
  return (void *)(uintptr_t)(address + hhdm_offset);
}

uint64_t virt_to_phys(const void *address) {
  return (uint64_t)(uintptr_t)address - hhdm_offset;
}

void *dma_alloc_low32(size_t size, size_t align, uint64_t *physical) {
  uint64_t flags;
  uint64_t addr;
  uint64_t end;
  void *ptr;
  size_t a;

  if (physical != NULL)
    *physical = 0;
  if (size == 0 || !low_dma_pool_ready)
    return NULL;

  a = align;
  if (a < 16)
    a = 16;
  if ((a & (a - 1)) != 0)
    return NULL;

  flags = spin_lock_irqsave(&phys_lock);
  addr = (low_dma_pool_next + (a - 1)) & ~(uint64_t)(a - 1);
  if (addr < low_dma_pool_base || addr > low_dma_pool_end ||
      size > low_dma_pool_end - addr) {
    spin_unlock_irqrestore(&phys_lock, flags);
    return NULL;
  }
  end = addr + size;
  if (end < addr || end > DMA32_LIMIT) {
    spin_unlock_irqrestore(&phys_lock, flags);
    return NULL;
  }
  low_dma_pool_next = end;
  spin_unlock_irqrestore(&phys_lock, flags);

  ptr = phys_to_virt(addr);
  memset(ptr, 0, size);
  if (physical != NULL)
    *physical = addr;
  return ptr;
}

bool dma_low32_available(void) {
  return low_dma_pool_ready;
}
