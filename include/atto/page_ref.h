/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#pragma once

#include <stdbool.h>
#include <stdint.h>

void page_ref_set(uint64_t phys, uint16_t count);
void page_ref_inc(uint64_t phys);
bool page_ref_dec(uint64_t phys);
uint16_t page_ref_get(uint64_t phys);
