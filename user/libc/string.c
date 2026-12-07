/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include "atto.h"

size_t strlen(const char *s) {
  size_t n = 0;

  while (s[n] != '\0')
    n++;
  return n;
}

int strcmp(const char *a, const char *b) {
  while (*a != '\0' && *a == *b) {
    a++;
    b++;
  }
  return (unsigned char)*a - (unsigned char)*b;
}

int strncmp(const char *a, const char *b, size_t n) {
  size_t i;

  for (i = 0; i < n; i++) {
    unsigned char ca = (unsigned char)a[i];
    unsigned char cb = (unsigned char)b[i];

    if (ca != cb)
      return ca - cb;
    if (ca == '\0')
      return 0;
  }
  return 0;
}

int memcmp(const void *left, const void *right, size_t count) {
  const unsigned char *a = left;
  const unsigned char *b = right;
  size_t i;

  for (i = 0; i < count; i++) {
    if (a[i] != b[i])
      return (int)a[i] - (int)b[i];
  }
  return 0;
}

void *memcpy(void *dst, const void *src, size_t n) {
  unsigned char *d = (unsigned char *)dst;
  const unsigned char *s = (const unsigned char *)src;
  size_t i;

  for (i = 0; i < n; i++)
    d[i] = s[i];
  return dst;
}

void *memset(void *dst, int c, size_t n) {
  unsigned char *d = (unsigned char *)dst;
  size_t i;

  for (i = 0; i < n; i++)
    d[i] = (unsigned char)c;
  return dst;
}

char *strchr(const char *s, int c) {
  char ch = (char)c;

  for (;;) {
    if (*s == ch)
      return (char *)s;
    if (*s == '\0')
      return NULL;
    s++;
  }
}
