/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#pragma once

#include <atto/compiler.h>

#include <stdarg.h>

ATTO_PRINTF(1, 2) void printk(const char *format, ...);
ATTO_PRINTF(1, 0) void vprintk(const char *format, va_list args);
