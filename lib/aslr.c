/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/aslr.h>

#include <stddef.h>

uint64_t aslr_prng_next(uint64_t *state) {
  uint64_t x = *state;

  if (x == 0)
    x = 0x9e3779b97f4a7c15ULL;
  x ^= x << 13;
  x ^= x >> 7;
  x ^= x << 17;
  *state = x;
  return x;
}

uint64_t aslr_page_align_down(uint64_t value) {
  return value & ~(uint64_t)(0x1000 - 1);
}

struct aslr_layout aslr_pick_layout(uint64_t *state, uint64_t exe_base,
                                    uint64_t stack_top, uint64_t mmap_base,
                                    uint64_t page_size) {
  struct aslr_layout out;
  uint64_t exe_slots;
  uint64_t stack_slots;
  uint64_t mmap_slots;
  uint64_t r1;
  uint64_t r2;
  uint64_t r3;

  out.exe_base = exe_base;
  out.stack_top = stack_top;
  out.mmap_base = mmap_base;

  if (state == NULL || *state == 0 || page_size == 0)
    return out;

  exe_slots = 256;   /* 1 MiB span */
  stack_slots = 64;  /* 256 KiB */
  mmap_slots = 4096; /* 16 MiB */

  r1 = aslr_prng_next(state);
  r2 = aslr_prng_next(state);
  r3 = aslr_prng_next(state);

  out.exe_base = exe_base + (r1 % exe_slots) * page_size;
  out.stack_top = stack_top - (r2 % stack_slots) * page_size;
  out.mmap_base = mmap_base + (r3 % mmap_slots) * page_size;

  /* Ensure basic non-overlap with fixed low exe/stack regions. */
  if (out.exe_base >= out.stack_top - 0x100000ULL ||
      out.mmap_base < 0x100000000ULL) {
    out.exe_base = exe_base;
    out.stack_top = stack_top;
    out.mmap_base = mmap_base;
  }

  out.exe_base = out.exe_base & ~(page_size - 1);
  out.stack_top = out.stack_top & ~(page_size - 1);
  out.mmap_base = out.mmap_base & ~(page_size - 1);
  return out;
}
