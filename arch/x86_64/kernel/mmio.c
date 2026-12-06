/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/mmio.h>
#include <atto/paging.h>
#include <atto/phys.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/*
 * Device mappings live above the LAPIC window and below the kernel image.
 * The range is large enough for all BARs we map during boot and does not
 * overlap the HHDM on x86_64.
 */
#define MMIO_BASE 0xffffc80000000000ULL
#define MMIO_LIMIT 0xffffcfffffffffffULL

static uint64_t mmio_next = MMIO_BASE;

void *mmio_map(uint64_t physical, size_t size) {
  uint64_t base;
  uint64_t virtual_address;
  size_t offset;
  size_t pages;
  size_t index;

  if (size == 0)
    return NULL;

  base = physical & ~(uint64_t)(ATTO_PAGE_SIZE - 1);
  offset = (size_t)(physical - base);
  if (size > SIZE_MAX - offset)
    return NULL;

  pages = (offset + size + ATTO_PAGE_SIZE - 1) / ATTO_PAGE_SIZE;
  if (pages == 0 || mmio_next > MMIO_LIMIT - pages * ATTO_PAGE_SIZE)
    return NULL;

  virtual_address = mmio_next;
  for (index = 0; index < pages; index++) {
    if (paging_virt_to_phys(virtual_address + index * ATTO_PAGE_SIZE) != 0)
      return NULL;
  }

  for (index = 0; index < pages; index++) {
    uint64_t page = base + index * ATTO_PAGE_SIZE;

    if (!paging_map_page(virtual_address + index * ATTO_PAGE_SIZE, page,
                         PAGING_WRITABLE | PAGING_WRITE_THROUGH |
                             PAGING_CACHE_DISABLE | PAGING_NO_EXECUTE))
      return NULL;
  }

  mmio_next += pages * ATTO_PAGE_SIZE;
  return (void *)(uintptr_t)(virtual_address + offset);
}
