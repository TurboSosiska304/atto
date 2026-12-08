/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/boot.h>
#include <atto/compiler.h>
#include <atto/cpu.h>

#include <limine.h>
#include <stddef.h>
#include <stdint.h>

#define LIMINE_REQUEST ATTO_USED ATTO_SECTION(".limine_requests")
#define LIMINE_START ATTO_USED ATTO_SECTION(".limine_requests_start_marker")
#define LIMINE_END ATTO_USED ATTO_SECTION(".limine_requests_end_marker")

LIMINE_START static volatile uint64_t limine_start_marker[4] =
    LIMINE_REQUESTS_START_MARKER;

LIMINE_REQUEST static volatile uint64_t limine_base_revision[3] =
    LIMINE_BASE_REVISION(3);

LIMINE_REQUEST static volatile struct limine_hhdm_request hhdm_request = {
    .id = LIMINE_HHDM_REQUEST_ID,
    .revision = 0,
};

LIMINE_REQUEST static volatile struct limine_memmap_request memmap_request = {
    .id = LIMINE_MEMMAP_REQUEST_ID,
    .revision = 0,
};

LIMINE_REQUEST static volatile struct limine_framebuffer_request
    framebuffer_request = {
        .id = LIMINE_FRAMEBUFFER_REQUEST_ID,
        .revision = 0,
};

LIMINE_REQUEST static volatile struct limine_module_request module_request = {
    .id = LIMINE_MODULE_REQUEST_ID,
    .revision = 0,
};

LIMINE_REQUEST static volatile struct limine_executable_address_request
    executable_address_request = {
        .id = LIMINE_EXECUTABLE_ADDRESS_REQUEST_ID,
        .revision = 0,
};

LIMINE_REQUEST static volatile struct limine_rsdp_request rsdp_request = {
    .id = LIMINE_RSDP_REQUEST_ID,
    .revision = 0,
};

LIMINE_END static volatile uint64_t limine_end_marker[2] =
    LIMINE_REQUESTS_END_MARKER;

static struct boot_memory_entry atto_memmap[BOOT_MAX_MEMORY_ENTRIES];
static struct boot_module atto_modules[BOOT_MAX_MODULES];

static enum boot_memory_type convert_memory_type(uint64_t type) {
  switch (type) {
  case LIMINE_MEMMAP_USABLE:
    return BOOT_MEMORY_USABLE;
  case LIMINE_MEMMAP_RESERVED:
    return BOOT_MEMORY_RESERVED;
  case LIMINE_MEMMAP_ACPI_RECLAIMABLE:
    return BOOT_MEMORY_ACPI_RECLAIMABLE;
  case LIMINE_MEMMAP_ACPI_NVS:
    return BOOT_MEMORY_ACPI_NVS;
  case LIMINE_MEMMAP_BAD_MEMORY:
    return BOOT_MEMORY_BAD;
  case LIMINE_MEMMAP_BOOTLOADER_RECLAIMABLE:
    return BOOT_MEMORY_BOOTLOADER;
  case LIMINE_MEMMAP_EXECUTABLE_AND_MODULES:
    return BOOT_MEMORY_KERNEL;
  case LIMINE_MEMMAP_FRAMEBUFFER:
    return BOOT_MEMORY_FRAMEBUFFER;
  case LIMINE_MEMMAP_RESERVED_MAPPED:
    return BOOT_MEMORY_RESERVED_MAPPED;
  default:
    return BOOT_MEMORY_RESERVED;
  }
}

static uint64_t copy_memmap(const struct limine_memmap_response *response) {
  uint64_t count = response->entry_count;
  uint64_t index;

  if (count > BOOT_MAX_MEMORY_ENTRIES)
    count = BOOT_MAX_MEMORY_ENTRIES;

  for (index = 0; index < count; index++) {
    const struct limine_memmap_entry *entry = response->entries[index];

    atto_memmap[index].base = entry->base;
    atto_memmap[index].length = entry->length;
    atto_memmap[index].type = convert_memory_type(entry->type);
  }

  return count;
}

void limine_main(void);

void limine_main(void) {
  struct boot_info info = {0};

  if (!LIMINE_BASE_REVISION_SUPPORTED(limine_base_revision))
    cpu_halt_forever();

  if (hhdm_request.response != NULL) {
    info.hhdm_available = true;
    info.hhdm_offset = hhdm_request.response->offset;
  }

  if (memmap_request.response != NULL) {
    info.memmap_entries = copy_memmap(memmap_request.response);
    info.memmap = atto_memmap;
  }

  if (framebuffer_request.response != NULL) {
    const struct limine_framebuffer_response *response =
        framebuffer_request.response;
    uint64_t best_index = response->framebuffer_count;
    uint32_t best_score = 0;
    uint64_t index;

    info.framebuffer_count = response->framebuffer_count;
    for (index = 0; index < response->framebuffer_count; index++) {
      const struct limine_framebuffer *framebuffer =
          response->framebuffers[index];
      uint32_t score;

      if (framebuffer == NULL || framebuffer->address == NULL)
        continue;
      if (framebuffer->memory_model != LIMINE_FRAMEBUFFER_RGB)
        continue;
      if (framebuffer->bpp != 32 && framebuffer->bpp != 24 &&
          framebuffer->bpp != 16)
        continue;
      if (framebuffer->width == 0 || framebuffer->height == 0 ||
          framebuffer->pitch == 0)
        continue;
      if (framebuffer->red_mask_size == 0 ||
          framebuffer->green_mask_size == 0 || framebuffer->blue_mask_size == 0)
        continue;
      if (framebuffer->pitch <
          framebuffer->width * ((uint64_t)framebuffer->bpp / 8U))
        continue;

      score = (uint32_t)framebuffer->bpp;
      if (framebuffer->width == 1024 && framebuffer->height == 768)
        score += 1000U;
      if (score > best_score) {
        best_score = score;
        best_index = index;
      }
    }

    if (best_index < response->framebuffer_count) {
      const struct limine_framebuffer *framebuffer =
          response->framebuffers[best_index];

      info.framebuffer.address = framebuffer->address;
      info.framebuffer.width = framebuffer->width;
      info.framebuffer.height = framebuffer->height;
      info.framebuffer.pitch = framebuffer->pitch;
      info.framebuffer.bpp = framebuffer->bpp;
      info.framebuffer.memory_model = framebuffer->memory_model;
      info.framebuffer.red_mask_size = framebuffer->red_mask_size;
      info.framebuffer.red_mask_shift = framebuffer->red_mask_shift;
      info.framebuffer.green_mask_size = framebuffer->green_mask_size;
      info.framebuffer.green_mask_shift = framebuffer->green_mask_shift;
      info.framebuffer.blue_mask_size = framebuffer->blue_mask_size;
      info.framebuffer.blue_mask_shift = framebuffer->blue_mask_shift;
      info.framebuffer_available = true;
    }
  }

  if (module_request.response != NULL) {
    uint64_t count = module_request.response->module_count;
    uint64_t index;

    if (count > BOOT_MAX_MODULES)
      count = BOOT_MAX_MODULES;

    for (index = 0; index < count; index++) {
      const struct limine_file *file = module_request.response->modules[index];

      atto_modules[index].address = file->address;
      atto_modules[index].size = file->size;
      atto_modules[index].path = file->path;
    }

    info.module_count = count;
    info.modules = atto_modules;
  }

  if (executable_address_request.response != NULL) {
    info.executable_physical_base =
        executable_address_request.response->physical_base;
    info.executable_virtual_base =
        executable_address_request.response->virtual_base;
  }

  if (rsdp_request.response != NULL && rsdp_request.response->address != NULL)
    info.rsdp_address = (uint64_t)(uintptr_t)rsdp_request.response->address;

  kernel_main(&info);
  cpu_halt_forever();
}
