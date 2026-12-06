/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#pragma once

#include <atto/compiler.h>

#include <stdint.h>

ATTO_NORETURN void enter_user_mode(uint64_t entry, uint64_t stack);
