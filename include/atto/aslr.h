/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#pragma once

#include <stdint.h>

struct aslr_layout {
  uint64_t exe_base;
  uint64_t stack_top;
  uint64_t mmap_base;
};

uint64_t aslr_prng_next(uint64_t *state);
uint64_t aslr_page_align_down(uint64_t value);

struct aslr_layout aslr_pick_layout(uint64_t *state, uint64_t exe_base,
                                    uint64_t stack_top, uint64_t mmap_base,
                                    uint64_t page_size);
