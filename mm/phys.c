/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/boot.h>
#include <atto/phys.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define PHYS_LOW_MEMORY_LIMIT 0x100000ULL

static uint64_t hhdm_offset;
static uint64_t bump_next;
static uint64_t bump_end;
static bool is_initialized;

static uint64_t align_up(uint64_t value, uint64_t alignment) {
  return (value + alignment - 1) & ~(alignment - 1);
}

static uint64_t align_down(uint64_t value, uint64_t alignment) {
  return value & ~(alignment - 1);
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

bool phys_alloc_init(const struct boot_info *info) {
  uint64_t best_base = 0;
  uint64_t best_size = 0;
  uint64_t index;

  if (!info->hhdm_available || info->memmap == NULL)
    return false;

  hhdm_offset = info->hhdm_offset;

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

  bump_next = best_base;
  bump_end = best_base + best_size;
  is_initialized = true;
  return true;
}

uint64_t phys_alloc_pages(uint64_t count) {
  uint64_t bytes;
  uint64_t page;

  if (!is_initialized || count == 0)
    return 0;

  if (count > UINT64_MAX / ATTO_PAGE_SIZE)
    return 0;

  bytes = count * ATTO_PAGE_SIZE;
  if (bump_next > bump_end || bytes > bump_end - bump_next)
    return 0;

  page = bump_next;
  bump_next += bytes;
  return page;
}

uint64_t phys_alloc_page(void) {
  return phys_alloc_pages(1);
}

void phys_free_page(uint64_t page) {
  (void)page;
}

void *phys_to_virt(uint64_t address) {
  return (void *)(uintptr_t)(address + hhdm_offset);
}

uint64_t virt_to_phys(const void *address) {
  return (uint64_t)(uintptr_t)address - hhdm_offset;
}
