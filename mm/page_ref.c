/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/page_ref.h>

#include <stdint.h>

#define PAGE_REF_MAX_PAGES (1U << 20)

static uint16_t page_references[PAGE_REF_MAX_PAGES];

static bool page_index(uint64_t phys, uint32_t *index) {
  uint64_t page = phys >> 12;

  if (page >= PAGE_REF_MAX_PAGES)
    return false;

  *index = (uint32_t)page;
  return true;
}

void page_ref_set(uint64_t phys, uint16_t count) {
  uint32_t index;

  if (page_index(phys, &index))
    page_references[index] = count;
}

void page_ref_inc(uint64_t phys) {
  uint32_t index;

  if (!page_index(phys, &index))
    return;
  if (page_references[index] != UINT16_MAX)
    page_references[index]++;
}

bool page_ref_dec(uint64_t phys) {
  uint32_t index;

  if (!page_index(phys, &index))
    return false;
  if (page_references[index] == 0)
    return false;

  page_references[index]--;
  return page_references[index] == 0;
}

uint16_t page_ref_get(uint64_t phys) {
  uint32_t index;

  if (!page_index(phys, &index))
    return 0;

  return page_references[index];
}
