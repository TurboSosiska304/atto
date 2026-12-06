/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#pragma once

#include <stdbool.h>
#include <stdint.h>

bool lapic_init(void);
bool lapic_available(void);
uint32_t lapic_id(void);
uint32_t lapic_version(void);

void lapic_timer_start(uint32_t initial_count);
void lapic_timer_stop(void);
uint64_t lapic_timer_ticks(void);

void lapic_eoi(void);
