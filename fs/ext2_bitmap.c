/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/ext2_bitmap.h>

#include <stdbool.h>
#include <stdint.h>

bool ext2_bitmap_test(const uint8_t *bitmap, uint32_t index) {
  return (bitmap[index / 8] & (uint8_t)(1U << (index % 8))) != 0;
}

void ext2_bitmap_set(uint8_t *bitmap, uint32_t index) {
  bitmap[index / 8] |= (uint8_t)(1U << (index % 8));
}

void ext2_bitmap_clear(uint8_t *bitmap, uint32_t index) {
  bitmap[index / 8] &= (uint8_t)~(1U << (index % 8));
}
