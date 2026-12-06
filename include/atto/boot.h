/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#pragma once

#include <stdbool.h>
#include <stdint.h>

#define BOOT_MAX_MEMORY_ENTRIES 128
#define BOOT_MAX_MODULES 4

enum boot_memory_type {
  BOOT_MEMORY_USABLE = 0,
  BOOT_MEMORY_RESERVED,
  BOOT_MEMORY_ACPI_RECLAIMABLE,
  BOOT_MEMORY_ACPI_NVS,
  BOOT_MEMORY_BAD,
  BOOT_MEMORY_BOOTLOADER,
  BOOT_MEMORY_KERNEL,
  BOOT_MEMORY_FRAMEBUFFER,
  BOOT_MEMORY_RESERVED_MAPPED,
};

struct boot_memory_entry {
  uint64_t base;
  uint64_t length;
  enum boot_memory_type type;
};

struct boot_module {
  const void *address;
  uint64_t size;
  const char *path;
};

struct boot_info {
  bool hhdm_available;
  uint64_t hhdm_offset;
  uint64_t memmap_entries;
  const struct boot_memory_entry *memmap;
  uint64_t module_count;
  const struct boot_module *modules;
  uint64_t framebuffer_count;
  uint64_t executable_physical_base;
  uint64_t executable_virtual_base;
};

void kernel_main(const struct boot_info *info);
