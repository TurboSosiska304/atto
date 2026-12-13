/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/aslr.h>

#include "test.h"

void test_aslr_prng_deterministic(void) {
  uint64_t s1 = 12345;
  uint64_t s2 = 12345;

  TEST_ASSERT_EQ_UINT(aslr_prng_next(&s1), aslr_prng_next(&s2));
  TEST_ASSERT_EQ_UINT(aslr_prng_next(&s1), aslr_prng_next(&s2));
}

void test_aslr_prng_nonzero(void) {
  uint64_t s = 0;
  uint64_t v = aslr_prng_next(&s);

  TEST_ASSERT(v != 0);
  TEST_ASSERT(s != 0);
}

void test_aslr_layout_aligned_and_in_range(void) {
  uint64_t seed = 0x12345678abcdefULL;
  struct aslr_layout l =
      aslr_pick_layout(&seed, 0x400000, 0x800000, 0x100000000ULL, 0x1000);

  TEST_ASSERT_EQ_UINT(0, l.exe_base & 0xfff);
  TEST_ASSERT_EQ_UINT(0, l.stack_top & 0xfff);
  TEST_ASSERT_EQ_UINT(0, l.mmap_base & 0xfff);
  TEST_ASSERT(l.exe_base >= 0x400000);
  TEST_ASSERT(l.exe_base < 0x400000 + 256 * 0x1000);
  TEST_ASSERT(l.stack_top <= 0x800000);
  TEST_ASSERT(l.stack_top > 0x800000 - 64 * 0x1000);
  TEST_ASSERT(l.mmap_base >= 0x100000000ULL);
  TEST_ASSERT(l.mmap_base < 0x100000000ULL + 4096 * 0x1000);
  TEST_ASSERT(l.exe_base < l.stack_top);
}

void test_aslr_layout_fallback_on_zero_seed(void) {
  uint64_t seed = 0;
  struct aslr_layout l =
      aslr_pick_layout(&seed, 0x400000, 0x800000, 0x100000000ULL, 0x1000);

  TEST_ASSERT_EQ_UINT(0x400000ULL, l.exe_base);
  TEST_ASSERT_EQ_UINT(0x800000ULL, l.stack_top);
  TEST_ASSERT_EQ_UINT(0x100000000ULL, l.mmap_base);
}
