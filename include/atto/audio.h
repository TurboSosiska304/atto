/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#pragma once

#include <stdbool.h>

/** Initialize Intel HDA audio output. */
bool hda_init(void);

/** Play the built-in Bach Minuet test melody when HDA is available. */
bool hda_play_test_tone(void);
