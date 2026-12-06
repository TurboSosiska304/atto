/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include "atto.h"

int putchar(int c) {
  unsigned char ch = (unsigned char)c;

  if (write(1, &ch, 1) != 1)
    return -1;
  return (int)ch;
}

int puts(const char *s) {
  size_t n = strlen(s);

  if (write(1, s, n) != (long)n)
    return -1;
  if (write(1, "\n", 1) != 1)
    return -1;
  return 0;
}
