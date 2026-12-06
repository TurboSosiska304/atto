/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/paging.h>
#include <atto/phys.h>
#include <atto/string.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define PAGING_ENTRIES 512

static uint64_t read_cr3(void) {
  uint64_t value;

  __asm__ volatile("mov %%cr3, %0" : "=r"(value));
  return value;
}

static uint64_t *table_from_entry(uint64_t entry) {
  return phys_to_virt(entry & PAGING_ADDRESS_MASK);
}

static uint64_t *next_table(uint64_t *table, uint16_t index, bool *ok,
                            bool user) {
  uint64_t entry = table[index];
  uint64_t page;
  uint64_t *next;

  if ((entry & PAGING_PRESENT) != 0) {
    if ((entry & PAGING_HUGE) != 0 || (user && (entry & PAGING_USER) == 0)) {
      *ok = false;
      return NULL;
    }
    return table_from_entry(entry);
  }

  page = phys_alloc_page();
  if (page == 0) {
    *ok = false;
    return NULL;
  }

  next = phys_to_virt(page);
  memset(next, 0, ATTO_PAGE_SIZE);
  table[index] =
      page | PAGING_PRESENT | PAGING_WRITABLE | (user ? PAGING_USER : 0);
  return next;
}

bool paging_map_page(uint64_t virt, uint64_t phys, uint64_t flags) {
  uint64_t *pml4 = phys_to_virt(read_cr3() & PAGING_ADDRESS_MASK);
  uint16_t pml4_index = (uint16_t)((virt >> 39) & 0x1ff);
  uint16_t pdpt_index = (uint16_t)((virt >> 30) & 0x1ff);
  uint16_t pd_index = (uint16_t)((virt >> 21) & 0x1ff);
  uint16_t pt_index = (uint16_t)((virt >> 12) & 0x1ff);
  uint64_t *pdpt;
  uint64_t *pd;
  uint64_t *pt;
  bool ok = true;
  bool user = (flags & PAGING_USER) != 0;

  pdpt = next_table(pml4, pml4_index, &ok, user);
  if (!ok)
    return false;

  pd = next_table(pdpt, pdpt_index, &ok, user);
  if (!ok)
    return false;

  pt = next_table(pd, pd_index, &ok, user);
  if (!ok)
    return false;

  pt[pt_index] = (phys & PAGING_ADDRESS_MASK) | flags | PAGING_PRESENT;
  __asm__ volatile("invlpg (%0)" : : "r"(virt) : "memory");
  return true;
}

uint64_t paging_virt_to_phys(uint64_t virt) {
  uint64_t *pml4 = phys_to_virt(read_cr3() & PAGING_ADDRESS_MASK);
  uint16_t pml4_index = (uint16_t)((virt >> 39) & 0x1ff);
  uint16_t pdpt_index = (uint16_t)((virt >> 30) & 0x1ff);
  uint16_t pd_index = (uint16_t)((virt >> 21) & 0x1ff);
  uint16_t pt_index = (uint16_t)((virt >> 12) & 0x1ff);
  uint64_t entry = pml4[pml4_index];
  uint64_t *pdpt;
  uint64_t *pd;
  uint64_t *pt;

  if ((entry & PAGING_PRESENT) == 0)
    return 0;

  pdpt = table_from_entry(entry);
  entry = pdpt[pdpt_index];
  if ((entry & PAGING_PRESENT) == 0)
    return 0;
  if ((entry & PAGING_HUGE) != 0)
    return (entry & ~((1ULL << 30) - 1)) | (virt & ((1ULL << 30) - 1));

  pd = table_from_entry(entry);
  entry = pd[pd_index];
  if ((entry & PAGING_PRESENT) == 0)
    return 0;
  if ((entry & PAGING_HUGE) != 0)
    return (entry & ~((1ULL << 21) - 1)) | (virt & ((1ULL << 21) - 1));

  pt = table_from_entry(entry);
  entry = pt[pt_index];
  if ((entry & PAGING_PRESENT) == 0)
    return 0;

  return (entry & PAGING_ADDRESS_MASK) | (virt & (ATTO_PAGE_SIZE - 1));
}
