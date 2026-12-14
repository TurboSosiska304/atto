/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/page_ref.h>
#include <atto/paging.h>
#include <atto/panic.h>
#include <atto/phys.h>
#include <atto/printk.h>
#include <atto/string.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define PAGING_ENTRIES 512

static uint64_t kernel_cr3;

static uint64_t *table_from_entry(uint64_t entry);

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
}

uint64_t paging_kernel_cr3(void) {
  return kernel_cr3;
}

void paging_switch(uint64_t cr3) {
  cr3 &= PAGING_ADDRESS_MASK;

  if (cr3 == 0)
    return;

  write_cr3(cr3);
}

void paging_flush_tlb(void) {
  write_cr3(read_cr3() & PAGING_ADDRESS_MASK);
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
    if ((entry & PAGING_USER) == 0)
      continue;
    if (level > 1 && (entry & PAGING_HUGE) != 0)
      return false;

    if (level == 1) {
      page_ref_inc(entry & PAGING_ADDRESS_MASK);
      /*
       * Shared device mappings stay writable and shared in both address
       * spaces. Making them COW would redirect the parent's writes to a
       * private page while the device keeps reading the original one.
       */
      if ((entry & PAGING_SHARED) != 0) {
        child[index] = entry;
        continue;
      }
      if ((entry & PAGING_WRITABLE) != 0) {
        entry = (entry & ~PAGING_WRITABLE) | PAGING_COW;
        parent[index] = entry;
      }
      child[index] = entry;
      continue;
    }

    phys = phys_alloc_page();
    if (phys == 0)
      return false;

    next = phys_to_virt(phys);
    memset(next, 0, ATTO_PAGE_SIZE);
    if (!copy_table(phys_to_virt(entry & PAGING_ADDRESS_MASK), next, level - 1,
                    false))
      return false;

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

  if (!copy_table(parent_pml4, child_pml4, 4, true)) {
    paging_destroy_address_space(child_cr3);
    return 0;
  }

  paging_flush_tlb();
  return child_cr3;
}

static void free_table(uint64_t *table, unsigned int level) {
  size_t index;

  for (index = 0; index < PAGING_ENTRIES; index++) {
    uint64_t entry = table[index];

    if ((entry & PAGING_PRESENT) == 0)
      continue;
    if ((entry & PAGING_USER) == 0)
      continue;
    if (level > 1 && (entry & PAGING_HUGE) != 0)
      continue;

    if (level == 1) {
      uint64_t phys = entry & PAGING_ADDRESS_MASK;

      if (page_ref_dec(phys))
        phys_free_page(phys);
    } else {
      free_table(phys_to_virt(entry & PAGING_ADDRESS_MASK), level - 1);
    }
  }

  phys_free_page(virt_to_phys(table));
}

void paging_destroy_address_space(uint64_t cr3) {
  cr3 &= PAGING_ADDRESS_MASK;

  if (cr3 == 0 || cr3 == kernel_cr3)
    return;

  free_table(phys_to_virt(cr3), 4);
}

bool paging_handle_cow(uint64_t virt) {
  uint64_t current = read_cr3() & PAGING_ADDRESS_MASK;
  uint64_t *pml4 = phys_to_virt(current);
  uint16_t pml4_index = (uint16_t)((virt >> 39) & 0x1ff);
  uint16_t pdpt_index = (uint16_t)((virt >> 30) & 0x1ff);
  uint16_t pd_index = (uint16_t)((virt >> 21) & 0x1ff);
  uint16_t pt_index = (uint16_t)((virt >> 12) & 0x1ff);
  uint64_t entry = pml4[pml4_index];
  uint64_t *pdpt;
  uint64_t *pd;
  uint64_t *pt;
  uint64_t old_phys;
  uint64_t new_phys;

  if ((entry & PAGING_PRESENT) == 0)
    return false;

  pdpt = table_from_entry(entry);
  entry = pdpt[pdpt_index];
  if ((entry & PAGING_PRESENT) == 0)
    return false;

  pd = table_from_entry(entry);
  entry = pd[pd_index];
  if ((entry & PAGING_PRESENT) == 0)
    return false;
  if ((entry & PAGING_HUGE) != 0)
    return false;

  pt = table_from_entry(entry);
  entry = pt[pt_index];
  if ((entry & PAGING_PRESENT) == 0 || (entry & PAGING_USER) == 0 ||
      (entry & PAGING_COW) == 0)
    return false;

  old_phys = entry & PAGING_ADDRESS_MASK;
  new_phys = phys_alloc_page();
  if (new_phys == 0)
    return false;

  memcpy(phys_to_virt(new_phys), phys_to_virt(old_phys), ATTO_PAGE_SIZE);
  page_ref_set(new_phys, 1);
  pt[pt_index] =
      new_phys | (entry & ~PAGING_ADDRESS_MASK & ~PAGING_COW) | PAGING_WRITABLE;
  __asm__ volatile("invlpg (%0)" : : "r"(virt) : "memory");

  if (page_ref_dec(old_phys))
    phys_free_page(old_phys);

  return true;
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

  if ((cr3 & PAGING_ADDRESS_MASK) == (read_cr3() & PAGING_ADDRESS_MASK))
    __asm__ volatile("invlpg (%0)" : : "r"(virt) : "memory");

  return true;
}

bool paging_map_page(uint64_t virt, uint64_t phys, uint64_t flags) {
  return paging_map_page_in(read_cr3() & PAGING_ADDRESS_MASK, virt, phys,
                            flags);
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

bool paging_unmap_page_in(uint64_t cr3, uint64_t virt, uint64_t *phys_out) {
  uint64_t *pml4 = phys_to_virt(cr3 & PAGING_ADDRESS_MASK);
  uint16_t pml4_index = (uint16_t)((virt >> 39) & 0x1ff);
  uint16_t pdpt_index = (uint16_t)((virt >> 30) & 0x1ff);
  uint16_t pd_index = (uint16_t)((virt >> 21) & 0x1ff);
  uint16_t pt_index = (uint16_t)((virt >> 12) & 0x1ff);
  uint64_t entry;
  uint64_t *pdpt;
  uint64_t *pd;
  uint64_t *pt;

  if (phys_out != NULL)
    *phys_out = 0;

  entry = pml4[pml4_index];
  if ((entry & PAGING_PRESENT) == 0)
    return false;
  pdpt = table_from_entry(entry);
  entry = pdpt[pdpt_index];
  if ((entry & PAGING_PRESENT) == 0 || (entry & PAGING_HUGE) != 0)
    return false;
  pd = table_from_entry(entry);
  entry = pd[pd_index];
  if ((entry & PAGING_PRESENT) == 0 || (entry & PAGING_HUGE) != 0)
    return false;
  pt = table_from_entry(entry);
  entry = pt[pt_index];
  if ((entry & PAGING_PRESENT) == 0)
    return false;

  if (phys_out != NULL)
    *phys_out = entry & PAGING_ADDRESS_MASK;
  pt[pt_index] = 0;
  if ((cr3 & PAGING_ADDRESS_MASK) == (read_cr3() & PAGING_ADDRESS_MASK))
    __asm__ volatile("invlpg (%0)" : : "r"(virt) : "memory");
  return true;
}

static bool split_huge_pd(uint64_t *pd, uint16_t pd_index) {
  uint64_t entry = pd[pd_index];
  uint64_t base;
  uint64_t flags;
  uint64_t phys;
  uint64_t *pt;
  size_t i;

  if ((entry & PAGING_PRESENT) == 0 || (entry & PAGING_HUGE) == 0)
    return false;

  base = entry & ~((1ULL << 21) - 1);
  flags = (entry & (PAGING_WRITABLE | PAGING_USER | PAGING_WRITE_THROUGH |
                    PAGING_CACHE_DISABLE | PAGING_GLOBAL | PAGING_NO_EXECUTE)) |
          PAGING_PRESENT;
  phys = phys_alloc_page();
  if (phys == 0)
    return false;

  pt = phys_to_virt(phys);
  for (i = 0; i < PAGING_ENTRIES; i++)
    pt[i] = (base + (uint64_t)i * ATTO_PAGE_SIZE) | flags;

  pd[pd_index] = phys | PAGING_PRESENT | PAGING_WRITABLE | PAGING_USER;
  return true;
}

extern char __text_start[];
extern char __text_end[];
extern char __rodata_start[];
extern char __rodata_end[];
extern char __data_start[];
extern char __data_end[];

static void protect_range(uint64_t cr3, uint64_t start, uint64_t end,
                          uint64_t set_flags, uint64_t clear_flags,
                          const char *name) {
  uint64_t addr = start & ~(uint64_t)(ATTO_PAGE_SIZE - 1);
  uint64_t limit = (end + ATTO_PAGE_SIZE - 1) & ~(uint64_t)(ATTO_PAGE_SIZE - 1);

  for (; addr < limit; addr += ATTO_PAGE_SIZE) {
    if (!paging_protect_page_in(cr3, addr, set_flags, clear_flags)) {
      /* Mapping may be absent or use an unsupported huge level. */
      printk("atto: wx: could not protect %s page %p\n", name, (void *)addr);
    }
  }
}

void paging_enforce_kernel_wx(void) {
  uint64_t cr3 = read_cr3() & PAGING_ADDRESS_MASK;
  uint64_t text_start = (uint64_t)(uintptr_t)__text_start;
  uint64_t text_end = (uint64_t)(uintptr_t)__text_end;
  uint64_t ro_start = (uint64_t)(uintptr_t)__rodata_start;
  uint64_t ro_end = (uint64_t)(uintptr_t)__rodata_end;
  uint64_t data_start = (uint64_t)(uintptr_t)__data_start;
  uint64_t data_end = (uint64_t)(uintptr_t)__data_end;

  /* Text: executable, not writable. */
  protect_range(cr3, text_start, text_end, 0, PAGING_WRITABLE, "text");
  /* Rodata: not writable, not executable. */
  protect_range(cr3, ro_start, ro_end, PAGING_NO_EXECUTE, PAGING_WRITABLE,
                "rodata");
  /* Data/BSS: writable, not executable. */
  protect_range(cr3, data_start, data_end, PAGING_WRITABLE | PAGING_NO_EXECUTE,
                0, "data");
  paging_flush_tlb();
}

static bool range_is_wx(uint64_t cr3, uint64_t start, uint64_t end,
                        const char *name) {
  uint64_t addr = start & ~(uint64_t)(ATTO_PAGE_SIZE - 1);
  uint64_t limit = (end + ATTO_PAGE_SIZE - 1) & ~(uint64_t)(ATTO_PAGE_SIZE - 1);
  bool bad = false;

  for (; addr < limit; addr += ATTO_PAGE_SIZE) {
    uint64_t *pml4 = phys_to_virt(cr3 & PAGING_ADDRESS_MASK);
    uint16_t pml4_index = (uint16_t)((addr >> 39) & 0x1ff);
    uint16_t pdpt_index = (uint16_t)((addr >> 30) & 0x1ff);
    uint16_t pd_index = (uint16_t)((addr >> 21) & 0x1ff);
    uint16_t pt_index = (uint16_t)((addr >> 12) & 0x1ff);
    uint64_t entry;
    uint64_t *pdpt;
    uint64_t *pd;
    uint64_t *pt;

    entry = pml4[pml4_index];
    if ((entry & PAGING_PRESENT) == 0)
      continue;
    pdpt = table_from_entry(entry);
    entry = pdpt[pdpt_index];
    if ((entry & PAGING_PRESENT) == 0)
      continue;
    if ((entry & PAGING_HUGE) != 0) {
      if ((entry & PAGING_WRITABLE) != 0 && (entry & PAGING_NO_EXECUTE) == 0) {
        printk("atto: wx: W+X huge %s va=%p pte=%p\n", name, (void *)addr,
               (void *)entry);
        bad = true;
      }
      addr = (addr | ((1ULL << 30) - 1)) & ~((uint64_t)ATTO_PAGE_SIZE - 1);
      continue;
    }
    pd = table_from_entry(entry);
    entry = pd[pd_index];
    if ((entry & PAGING_PRESENT) == 0)
      continue;
    if ((entry & PAGING_HUGE) != 0) {
      if ((entry & PAGING_WRITABLE) != 0 && (entry & PAGING_NO_EXECUTE) == 0) {
        printk("atto: wx: W+X huge %s va=%p pte=%p\n", name, (void *)addr,
               (void *)entry);
        bad = true;
      }
      addr = (addr | ((1ULL << 21) - 1)) & ~((uint64_t)ATTO_PAGE_SIZE - 1);
      continue;
    }
    pt = table_from_entry(entry);
    entry = pt[pt_index];
    if ((entry & PAGING_PRESENT) == 0)
      continue;
    if ((entry & PAGING_WRITABLE) != 0 && (entry & PAGING_NO_EXECUTE) == 0) {
      printk("atto: wx: W+X %s va=%p pte=%p\n", name, (void *)addr,
             (void *)entry);
      bad = true;
    }
  }

  return bad;
}

void paging_check_kernel_wx(void) {
  uint64_t cr3 = read_cr3() & PAGING_ADDRESS_MASK;
  bool bad = false;

  bad |= range_is_wx(cr3, (uint64_t)(uintptr_t)__text_start,
                     (uint64_t)(uintptr_t)__text_end, "text");
  bad |= range_is_wx(cr3, (uint64_t)(uintptr_t)__rodata_start,
                     (uint64_t)(uintptr_t)__rodata_end, "rodata");
  bad |= range_is_wx(cr3, (uint64_t)(uintptr_t)__data_start,
                     (uint64_t)(uintptr_t)__data_end, "data");
  if (bad)
    panic("kernel W^X violation");
  printk("atto: wx self-check ok\n");
}

bool paging_protect_page_in(uint64_t cr3, uint64_t virt, uint64_t set_flags,
                            uint64_t clear_flags) {
  uint64_t *pml4 = phys_to_virt(cr3 & PAGING_ADDRESS_MASK);
  uint16_t pml4_index = (uint16_t)((virt >> 39) & 0x1ff);
  uint16_t pdpt_index = (uint16_t)((virt >> 30) & 0x1ff);
  uint16_t pd_index = (uint16_t)((virt >> 21) & 0x1ff);
  uint16_t pt_index = (uint16_t)((virt >> 12) & 0x1ff);
  uint64_t entry;
  uint64_t *pdpt;
  uint64_t *pd;
  uint64_t *pt;

  entry = pml4[pml4_index];
  if ((entry & PAGING_PRESENT) == 0)
    return false;
  pdpt = table_from_entry(entry);
  entry = pdpt[pdpt_index];
  if ((entry & PAGING_PRESENT) == 0 || (entry & PAGING_HUGE) != 0)
    return false;
  pd = table_from_entry(entry);
  entry = pd[pd_index];
  if ((entry & PAGING_PRESENT) == 0)
    return false;
  if ((entry & PAGING_HUGE) != 0) {
    if (!split_huge_pd(pd, pd_index))
      return false;
    entry = pd[pd_index];
  }
  pt = table_from_entry(entry);
  entry = pt[pt_index];
  if ((entry & PAGING_PRESENT) == 0)
    return false;

  entry |= set_flags;
  entry &= ~clear_flags;
  pt[pt_index] = entry;
  if ((cr3 & PAGING_ADDRESS_MASK) == (read_cr3() & PAGING_ADDRESS_MASK))
    __asm__ volatile("invlpg (%0)" : : "r"(virt) : "memory");
  return true;
}
