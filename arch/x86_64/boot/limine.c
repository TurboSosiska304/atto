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

LIMINE_END static volatile uint64_t limine_end_marker[2] =
    LIMINE_REQUESTS_END_MARKER;

void limine_main(void);

void limine_main(void) {
  struct boot_info info = {0};

  if (!LIMINE_BASE_REVISION_SUPPORTED(limine_base_revision))
    cpu_halt_forever();

  if (hhdm_request.response != NULL) {
    info.hhdm_available = true;
    info.hhdm_offset = hhdm_request.response->offset;
  }

  if (memmap_request.response != NULL)
    info.memmap_entries = memmap_request.response->entry_count;

  if (framebuffer_request.response != NULL)
    info.framebuffer_count = framebuffer_request.response->framebuffer_count;

  kernel_main(&info);
  cpu_halt_forever();
}
