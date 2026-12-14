/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#pragma once

#include <stdbool.h>
#include <stdint.h>

#define PAGING_PRESENT (1ULL << 0)
#define PAGING_WRITABLE (1ULL << 1)
#define PAGING_USER (1ULL << 2)
#define PAGING_WRITE_THROUGH (1ULL << 3)
#define PAGING_CACHE_DISABLE (1ULL << 4)
#define PAGING_ACCESSED (1ULL << 5)
#define PAGING_DIRTY (1ULL << 6)
#define PAGING_HUGE (1ULL << 7)
#define PAGING_GLOBAL (1ULL << 8)
#define PAGING_COW (1ULL << 9)
/*
 * Shared device mapping. fork must not turn these pages into copy-on-write
 * private copies: the device (for example a GPU dumb buffer) keeps reading the
 * original physical pages, so writes to the copy would silently never reach
 * the display.
 */
#define PAGING_SHARED (1ULL << 10)
#define PAGING_NO_EXECUTE (1ULL << 63)

#define PAGING_ADDRESS_MASK 0x000ffffffffff000ULL

void paging_init(void);
uint64_t paging_kernel_cr3(void);
uint64_t paging_create_address_space(void);
uint64_t paging_copy_address_space(uint64_t parent_cr3);
void paging_destroy_address_space(uint64_t cr3);
bool paging_handle_cow(uint64_t virt);
void paging_flush_tlb(void);
void paging_switch(uint64_t cr3);

bool paging_map_page(uint64_t virt, uint64_t phys, uint64_t flags);
bool paging_map_page_in(uint64_t cr3, uint64_t virt, uint64_t phys,
                        uint64_t flags);
bool paging_unmap_page_in(uint64_t cr3, uint64_t virt, uint64_t *phys_out);
bool paging_protect_page_in(uint64_t cr3, uint64_t virt, uint64_t set_flags,
                            uint64_t clear_flags);
uint64_t paging_virt_to_phys(uint64_t virt);
void paging_enforce_kernel_wx(void);
void paging_check_kernel_wx(void);
