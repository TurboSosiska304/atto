/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/dma.h>
#include <atto/phys.h>
#include <atto/string.h>

#include <stddef.h>
#include <stdint.h>

static unsigned int order_for_size(size_t size) {
  size_t pages = (size + ATTO_PAGE_SIZE - 1) / ATTO_PAGE_SIZE;
  unsigned int order = 0;

  if (pages == 0)
    pages = 1;
  while (((size_t)1 << order) < pages)
    order++;
  return order;
}

void *dma_alloc(size_t size, uint64_t *physical) {
  unsigned int order;
  uint64_t address;
  void *pointer;

  if (size == 0)
    return NULL;

  order = order_for_size(size);
  if (order >= ATTO_MAX_ORDER)
    return NULL;

  address = phys_alloc_order(order);
  if (address == 0)
    return NULL;

  pointer = phys_to_virt(address);
  memset(pointer, 0, (size_t)1 << (order + ATTO_PAGE_SHIFT));

  if (physical != NULL)
    *physical = address;
  return pointer;
}

void *dma_alloc_below(size_t size, uint64_t max_phys, uint64_t *physical) {
  unsigned int order;
  uint64_t address;
  void *pointer;

  if (size == 0)
    return NULL;

  order = order_for_size(size);
  if (order >= ATTO_MAX_ORDER)
    return NULL;

  address = phys_alloc_order_below(order, max_phys);
  if (address == 0)
    return NULL;

  pointer = phys_to_virt(address);
  memset(pointer, 0, (size_t)1 << (order + ATTO_PAGE_SHIFT));

  if (physical != NULL)
    *physical = address;
  return pointer;
}

void dma_free(void *pointer, size_t size) {
  unsigned int order;

  if (pointer == NULL || size == 0)
    return;

  order = order_for_size(size);
  if (order >= ATTO_MAX_ORDER)
    return;

  phys_free_order(virt_to_phys(pointer), order);
}
