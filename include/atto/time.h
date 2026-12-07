/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#pragma once

#include <stdint.h>

/**
 * Read the current UTC time from the CMOS real-time clock.
 *
 * Returns seconds since the Unix epoch, or 0 when the clock is unavailable
 * or the values are invalid.
 */
uint32_t time_now(void);
