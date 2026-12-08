/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/ext2_bitmap.h>

#include "test.h"

#include <stddef.h>
#include <stdint.h>
#include <string.h>

void test_ext2_bitmap_set_test_clear(void) {
  uint8_t map[4];

  memset(map, 0, sizeof(map));
  TEST_ASSERT(!ext2_bitmap_test(map, 0));
  ext2_bitmap_set(map, 0);
  TEST_ASSERT(ext2_bitmap_test(map, 0));
  TEST_ASSERT_EQ_UINT(0x01, map[0]);
  ext2_bitmap_clear(map, 0);
  TEST_ASSERT(!ext2_bitmap_test(map, 0));
  TEST_ASSERT_EQ_UINT(0x00, map[0]);
}

void test_ext2_bitmap_bit_positions(void) {
  uint8_t map[4];

  memset(map, 0, sizeof(map));
  ext2_bitmap_set(map, 7);
  ext2_bitmap_set(map, 8);
  ext2_bitmap_set(map, 15);
  TEST_ASSERT(!ext2_bitmap_test(map, 6));
  TEST_ASSERT(ext2_bitmap_test(map, 7));
  TEST_ASSERT(ext2_bitmap_test(map, 8));
  TEST_ASSERT(!ext2_bitmap_test(map, 9));
  TEST_ASSERT(ext2_bitmap_test(map, 15));
  TEST_ASSERT_EQ_UINT(0x80, map[0]);
  TEST_ASSERT_EQ_UINT(0x81, map[1]);
  TEST_ASSERT_EQ_UINT(0x00, map[2]);
}

void test_ext2_bitmap_clear_isolated(void) {
  uint8_t map[2];

  memset(map, 0xff, sizeof(map));
  ext2_bitmap_clear(map, 3);
  ext2_bitmap_clear(map, 8);
  TEST_ASSERT(!ext2_bitmap_test(map, 3));
  TEST_ASSERT(ext2_bitmap_test(map, 2));
  TEST_ASSERT(ext2_bitmap_test(map, 4));
  TEST_ASSERT(!ext2_bitmap_test(map, 8));
  TEST_ASSERT(ext2_bitmap_test(map, 9));
  TEST_ASSERT_EQ_UINT(0xf7, map[0]);
  TEST_ASSERT_EQ_UINT(0xfe, map[1]);
}

void test_ext2_bitmap_high_index(void) {
  uint8_t map[16];

  memset(map, 0, sizeof(map));
  ext2_bitmap_set(map, 127);
  TEST_ASSERT(ext2_bitmap_test(map, 127));
  TEST_ASSERT(!ext2_bitmap_test(map, 126));
  TEST_ASSERT_EQ_UINT(0x80, map[15]);
}
