/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#pragma once

#include <stdbool.h>
#include <stdint.h>

bool ext2_bitmap_test(const uint8_t *bitmap, uint32_t index);
void ext2_bitmap_set(uint8_t *bitmap, uint32_t index);
void ext2_bitmap_clear(uint8_t *bitmap, uint32_t index);
