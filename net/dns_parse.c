/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/string.h>

#include "net_internal.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

size_t net_dns_encode_name(uint8_t *buffer, size_t size, const char *name) {
  size_t position = 0;
  const char *cursor = name;

  if (name == NULL || name[0] == '\0')
    return 0;

  while (*cursor != '\0') {
    const char *start = cursor;
    size_t label = 0;

    while (*cursor != '\0' && *cursor != '.')
      cursor++;
    label = (size_t)(cursor - start);
    if (label == 0 || label > 63 || position + 1 + label >= size)
      return 0;
    buffer[position++] = (uint8_t)label;
    memcpy(buffer + position, start, label);
    position += label;
    if (*cursor == '.')
      cursor++;
  }

  if (position + 1 > size)
    return 0;
  buffer[position++] = 0;
  return position;
}

size_t net_dns_skip_name(const uint8_t *packet, size_t length, size_t offset) {
  size_t steps = 0;

  while (offset < length && steps < length) {
    uint8_t value = packet[offset];

    if ((value & 0xc0U) == 0xc0U) {
      if (offset + 1 >= length)
        return 0;
      return offset + 2;
    }
    if (value == 0)
      return offset + 1;
    if ((value & 0xc0U) != 0)
      return 0;
    offset += 1U + value;
    steps++;
  }

  return 0;
}

bool net_dns_name_equals(const uint8_t *packet, size_t length, size_t offset,
                         const char *name) {
  const char *cursor = name;
  size_t steps = 0;

  while (offset < length && steps < length) {
    uint8_t value = packet[offset];

    if ((value & 0xc0U) == 0xc0U) {
      uint16_t pointer;

      if (offset + 1 >= length)
        return false;
      pointer =
          (uint16_t)(((uint16_t)(value & 0x3fU) << 8) | packet[offset + 1]);
      offset = pointer;
      steps++;
      continue;
    }
    if (value == 0)
      return *cursor == '\0';
    if ((value & 0xc0U) != 0)
      return false;
    if (cursor != name && *cursor == '.')
      cursor++;
    if (offset + 1 + value > length)
      return false;
    offset++;
    if (strlen(cursor) < value)
      return false;
    if (memcmp(cursor, packet + offset, value) != 0)
      return false;
    cursor += value;
    offset += value;
    if (*cursor != '\0' && *cursor != '.')
      return false;
    steps++;
  }

  return false;
}

int net_dns_parse_aaaa_response(const uint8_t *reply, size_t length,
                                uint16_t id, const char *name,
                                struct net_ipv6 *address) {
  uint16_t flags;
  uint16_t qdcount;
  uint16_t ancount;
  size_t offset;
  uint16_t index;

  if (reply == NULL || name == NULL || address == NULL || length < 12)
    return -1;
  if (net_read_be16(reply + 0) != id)
    return -1;

  flags = net_read_be16(reply + 2);
  qdcount = net_read_be16(reply + 4);
  ancount = net_read_be16(reply + 6);
  if ((flags & 0x8000U) == 0)
    return -1;
  if ((flags & 0x000fU) != 0)
    return -2;

  offset = 12;
  for (index = 0; index < qdcount; index++) {
    size_t name_offset = offset;
    uint16_t qtype;
    uint16_t qclass;

    offset = net_dns_skip_name(reply, length, offset);
    if (offset == 0 || offset + 4 > length)
      return -1;
    qtype = net_read_be16(reply + offset);
    qclass = net_read_be16(reply + offset + 2);
    if (!net_dns_name_equals(reply, length, name_offset, name) || qtype != 28 ||
        qclass != 1)
      return -1;
    offset += 4;
  }

  for (index = 0; index < ancount; index++) {
    uint16_t type;
    uint16_t class;
    uint16_t rdlength;

    offset = net_dns_skip_name(reply, length, offset);
    if (offset == 0 || offset + 10 > length)
      return -1;
    type = net_read_be16(reply + offset);
    class = net_read_be16(reply + offset + 2);
    rdlength = net_read_be16(reply + offset + 8);
    offset += 10;
    if (offset + rdlength > length)
      return -1;
    if (type == 28 && class == 1 && rdlength == 16) {
      memcpy(address->bytes, reply + offset, 16);
      return 0;
    }
    offset += rdlength;
  }

  return -3;
}
