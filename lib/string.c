/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/string.h>

#include <stddef.h>
#include <stdint.h>

void *memset(void *dest, int value, size_t count) {
  unsigned char *bytes = dest;
  unsigned char byte = (unsigned char)value;
  size_t index;

  for (index = 0; index < count; index++)
    bytes[index] = byte;

  return dest;
}

void *memcpy(void *dest, const void *src, size_t count) {
  unsigned char *to = dest;
  const unsigned char *from = src;
  size_t index;

  for (index = 0; index < count; index++)
    to[index] = from[index];

  return dest;
}

void *memmove(void *dest, const void *src, size_t count) {
  unsigned char *to = dest;
  const unsigned char *from = src;

  if ((uintptr_t)to < (uintptr_t)from) {
    size_t index;

    for (index = 0; index < count; index++)
      to[index] = from[index];
  } else if ((uintptr_t)to > (uintptr_t)from) {
    size_t index = count;

    while (index != 0) {
      index--;
      to[index] = from[index];
    }
  }

  return dest;
}

size_t strlen(const char *text) {
  size_t length = 0;

  while (text[length] != '\0')
    length++;

  return length;
}

int strcmp(const char *left, const char *right) {
  while (*left != '\0' && *left == *right) {
    left++;
    right++;
  }

  return (int)(unsigned char)*left - (int)(unsigned char)*right;
}

int memcmp(const void *left, const void *right, size_t count) {
  const unsigned char *first = left;
  const unsigned char *second = right;
  size_t index;

  for (index = 0; index < count; index++) {
    if (first[index] != second[index])
      return (int)first[index] - (int)second[index];
  }

  return 0;
}
