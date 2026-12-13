/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#pragma once

#include <stdarg.h>

void setcdevname(const char *name, int preen);
void pfatal(const char *fmt, ...) __attribute__((__format__(__printf__, 1, 2)));
void perr(const char *fmt, ...) __attribute__((__format__(__printf__, 1, 2)));
void pwarn(const char *fmt, ...) __attribute__((__format__(__printf__, 1, 2)));
