/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include "net_internal.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

uint16_t net_checksum(const void *data, size_t length) {
  const uint8_t *bytes = data;
  uint32_t sum = 0;
  size_t index;

  for (index = 0; index + 1 < length; index += 2)
    sum += ((uint16_t)bytes[index] << 8) | bytes[index + 1];
  if (index < length)
    sum += (uint16_t)bytes[index] << 8;

  while ((sum >> 16) != 0)
    sum = (sum & 0xffffU) + (sum >> 16);

  return (uint16_t)~sum;
}

uint16_t net_checksum_parts(const void *first, size_t first_length,
                            const void *second, size_t second_length) {
  const uint8_t *bytes = first;
  uint32_t sum = 0;
  size_t index;
  bool odd = false;

  for (index = 0; index < first_length; index++) {
    if (!odd)
      sum += (uint16_t)bytes[index] << 8;
    else
      sum += bytes[index];
    odd = !odd;
  }

  bytes = second;
  for (index = 0; index < second_length; index++) {
    if (!odd)
      sum += (uint16_t)bytes[index] << 8;
    else
      sum += bytes[index];
    odd = !odd;
  }

  while ((sum >> 16) != 0)
    sum = (sum & 0xffffU) + (sum >> 16);

  return (uint16_t)~sum;
}
