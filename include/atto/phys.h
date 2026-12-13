/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#pragma once

#include <atto/boot.h>

#include <stdbool.h>
#include <stdint.h>

#define ATTO_PAGE_SHIFT 12
#define ATTO_PAGE_SIZE (1UL << ATTO_PAGE_SHIFT)
#define ATTO_MAX_ORDER 11

bool phys_alloc_init(const struct boot_info *info);

uint64_t phys_alloc_order(unsigned int order);
void phys_free_order(uint64_t page, unsigned int order);

uint64_t phys_alloc_page(void);
void phys_free_page(uint64_t page);

uint64_t phys_alloc_pages(uint64_t count);
void phys_free_pages(uint64_t page, uint64_t count);

uint64_t phys_total_usable(const struct boot_info *info);

/** Current physical memory accounting in bytes for /proc/meminfo. */
struct phys_stats {
  uint64_t total_bytes;
  uint64_t free_bytes;
};

void phys_stats_get(struct phys_stats *out);

void *phys_to_virt(uint64_t address);
uint64_t virt_to_phys(const void *address);
