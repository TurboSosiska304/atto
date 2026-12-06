/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/paging.h>
#include <atto/phys.h>
#include <atto/printk.h>
#include <atto/string.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define PAGING_ENTRIES 512

static uint64_t kernel_cr3;
static uint64_t current_cr3;

static uint64_t read_cr3(void) {
  uint64_t value;

  __asm__ volatile("mov %%cr3, %0" : "=r"(value));
  return value;
}

static void write_cr3(uint64_t value) {
  __asm__ volatile("mov %0, %%cr3" : : "r"(value) : "memory");
}

void paging_init(void) {
  kernel_cr3 = read_cr3() & PAGING_ADDRESS_MASK;
  current_cr3 = kernel_cr3;
}

uint64_t paging_kernel_cr3(void) {
  return kernel_cr3;
}

void paging_switch(uint64_t cr3) {
  cr3 &= PAGING_ADDRESS_MASK;

  if (cr3 == 0 || cr3 == current_cr3)
    return;

  write_cr3(cr3);
  current_cr3 = cr3;
}

static bool copy_table(uint64_t *parent, uint64_t *child, unsigned int level,
                       bool user_only) {
  size_t index;

  for (index = 0; index < PAGING_ENTRIES; index++) {
    uint64_t entry = parent[index];
    uint64_t phys;
    uint64_t *next;

    if ((entry & PAGING_PRESENT) == 0)
      continue;
    if (user_only && (entry & PAGING_USER) == 0)
      continue;
    if (level > 1 && (entry & PAGING_HUGE) != 0)
      return false;

    phys = phys_alloc_page();
    if (phys == 0)
      return false;

    next = phys_to_virt(phys);

    if (level == 1) {
      memcpy(next, phys_to_virt(entry & PAGING_ADDRESS_MASK), ATTO_PAGE_SIZE);
    } else {
      memset(next, 0, ATTO_PAGE_SIZE);
      if (!copy_table(phys_to_virt(entry & PAGING_ADDRESS_MASK), next,
                      level - 1, false))
        return false;
    }

    child[index] = (entry & ~PAGING_ADDRESS_MASK) | phys;
  }

  return true;
}

uint64_t paging_create_address_space(void) {
  uint64_t *kernel_pml4;
  uint64_t *pml4;
  uint64_t cr3;
  size_t index;

  if (kernel_cr3 == 0)
    return 0;

  cr3 = phys_alloc_page();
  if (cr3 == 0)
    return 0;

  pml4 = phys_to_virt(cr3);
  kernel_pml4 = phys_to_virt(kernel_cr3);

  memset(pml4, 0, ATTO_PAGE_SIZE);
  for (index = 256; index < PAGING_ENTRIES; index++)
    pml4[index] = kernel_pml4[index] & ~PAGING_USER;

  return cr3;
}

uint64_t paging_copy_address_space(uint64_t parent_cr3) {
  uint64_t *parent_pml4;
  uint64_t *child_pml4;
  uint64_t child_cr3;

  child_cr3 = paging_create_address_space();
  if (child_cr3 == 0)
    return 0;

  parent_pml4 = phys_to_virt(parent_cr3 & PAGING_ADDRESS_MASK);
  child_pml4 = phys_to_virt(child_cr3);

  if (!copy_table(parent_pml4, child_pml4, 4, true))
    return 0;

  return child_cr3;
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

bool paging_map_page_in(uint64_t cr3, uint64_t virt, uint64_t phys,
                        uint64_t flags) {
  uint64_t *pml4 = phys_to_virt(cr3 & PAGING_ADDRESS_MASK);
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

#ifdef CONFIG_ATTO_DEBUG_PAGING
  if (virt == 0x0000004000000000ULL) {
    printk("atto: pml4e=%p pdpte=%p pde=%p pte=%p\n", (void *)pml4[pml4_index],
           (void *)pdpt[pdpt_index], (void *)pd[pd_index],
           (void *)pt[pt_index]);
  }
#endif

  if ((cr3 & PAGING_ADDRESS_MASK) == current_cr3)
    __asm__ volatile("invlpg (%0)" : : "r"(virt) : "memory");

  return true;
}

bool paging_map_page(uint64_t virt, uint64_t phys, uint64_t flags) {
  return paging_map_page_in(current_cr3, virt, phys, flags);
}

uint64_t paging_virt_to_phys(uint64_t virt) {
  uint64_t *pml4 = phys_to_virt(current_cr3);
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
