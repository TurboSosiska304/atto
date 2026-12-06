/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#pragma once

#include <stdbool.h>
#include <stdint.h>

struct boot_info {
  bool hhdm_available;
  uint64_t hhdm_offset;
  uint64_t memmap_entries;
  uint64_t framebuffer_count;
};

void kernel_main(const struct boot_info *info);
