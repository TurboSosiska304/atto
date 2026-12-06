/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#pragma once

#define ATTO_NORETURN __attribute__((noreturn))
#define ATTO_USED __attribute__((used))
#define ATTO_SECTION(name) __attribute__((section(name)))
#define ATTO_PACKED __attribute__((packed))
#define ATTO_ALIGN(value) __attribute__((aligned(value)))
#define ATTO_UNUSED(value) ((void)(value))
#define ATTO_PRINTF(format_index, first_argument)                              \
  __attribute__((format(printf, format_index, first_argument)))
