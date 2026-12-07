/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/cpu.h>
#include <atto/errno.h>
#include <atto/net.h>
#include <atto/socket.h>
#include <atto/string.h>

#include "net_internal.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define DNS_PORT 53
#define DNS_HEADER_SIZE 12
#define DNS_TYPE_A 1
#define DNS_CLASS_IN 1
#define DNS_MAX_PACKET 512
#define DNS_MAX_NAME 255

static uint16_t dns_id_counter = 0x1234;

static size_t encode_name(uint8_t *buffer, size_t size, const char *name) {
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

static size_t skip_name(const uint8_t *packet, size_t length, size_t offset) {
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

static bool dns_name_equals(const uint8_t *packet, size_t length, size_t offset,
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

int net_dns_query(const char *name, uint32_t server, uint32_t *address) {
  struct net_socket *socket;
  uint8_t packet[DNS_MAX_PACKET];
  uint8_t reply[DNS_MAX_PACKET];
  size_t name_length;
  size_t length;
  uint16_t id;
  int attempt;
  int result = -ETIMEDOUT;

  if (name == NULL || address == NULL)
    return -EINVAL;
  if (server == 0)
    return -ENETUNREACH;

  socket = net_socket_alloc(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
  if (socket == NULL)
    return -ENOMEM;

  result = net_socket_bind(socket, AF_INET, NULL, 0);
  if (result < 0) {
    net_socket_free(socket);
    return result;
  }

  for (attempt = 0; attempt < 3; attempt++) {
    unsigned int spin = 0;
    unsigned int next_send = 0;
    const unsigned int limit = 3000;

    memset(packet, 0, sizeof(packet));
    id = ++dns_id_counter;
    net_write_be16(packet + 0, id);
    net_write_be16(packet + 2, 0x0100); /* RD */
    net_write_be16(packet + 4, 1);
    net_write_be16(packet + 6, 0);
    net_write_be16(packet + 8, 0);
    net_write_be16(packet + 10, 0);

    name_length = encode_name(packet + DNS_HEADER_SIZE,
                              sizeof(packet) - DNS_HEADER_SIZE - 4, name);
    if (name_length == 0) {
      net_socket_free(socket);
      return -EINVAL;
    }
    length = DNS_HEADER_SIZE + name_length;
    net_write_be16(packet + length, DNS_TYPE_A);
    net_write_be16(packet + length + 2, DNS_CLASS_IN);
    length += 4;

    while (spin < limit) {
      if (spin >= next_send) {
        (void)net_socket_sendto(socket, AF_INET, &server, DNS_PORT, packet,
                                length);
        next_send = spin + 300;
      }

      for (;;) {
        int family = 0;
        uint32_t source = 0;
        uint16_t source_port = 0;
        uint16_t flags;
        uint16_t qdcount;
        uint16_t ancount;
        size_t offset;
        uint16_t question_index;

        result = net_socket_recvfrom(socket, reply, sizeof(reply), &family,
                                     &source, &source_port);
        if (result == -EAGAIN)
          break;
        if (result < 0)
          continue;
        if ((size_t)result < DNS_HEADER_SIZE)
          continue;
        if (family != AF_INET || source != server || source_port != DNS_PORT)
          continue;
        if (net_read_be16(reply + 0) != id)
          continue;

        flags = net_read_be16(reply + 2);
        qdcount = net_read_be16(reply + 4);
        ancount = net_read_be16(reply + 6);
        if ((flags & 0x8000U) == 0)
          continue;
        if ((flags & 0x000fU) != 0) {
          net_socket_free(socket);
          return -ENOENT;
        }

        offset = DNS_HEADER_SIZE;
        for (question_index = 0; question_index < qdcount; question_index++) {
          size_t name_offset = offset;
          uint16_t qtype;
          uint16_t qclass;

          offset = skip_name(reply, (size_t)result, offset);
          if (offset == 0 || offset + 4 > (size_t)result) {
            offset = 0;
            break;
          }
          qtype = net_read_be16(reply + offset);
          qclass = net_read_be16(reply + offset + 2);
          if (!dns_name_equals(reply, (size_t)result, name_offset, name) ||
              qtype != DNS_TYPE_A || qclass != DNS_CLASS_IN) {
            offset = 0;
            break;
          }
          offset += 4;
        }
        if (offset == 0)
          continue;

        {
          uint16_t answer_index;

          for (answer_index = 0; answer_index < ancount; answer_index++) {
            uint16_t type;
            uint16_t class;
            uint16_t rdlength;

            offset = skip_name(reply, (size_t)result, offset);
            if (offset == 0 || offset + 10 > (size_t)result)
              break;
            type = net_read_be16(reply + offset);
            class = net_read_be16(reply + offset + 2);
            rdlength = net_read_be16(reply + offset + 8);
            offset += 10;
            if (offset + rdlength > (size_t)result)
              break;
            if (type == DNS_TYPE_A && class == DNS_CLASS_IN && rdlength == 4) {
              memcpy(address, reply + offset, 4);
              net_socket_free(socket);
              return 0;
            }
            offset += rdlength;
          }
        }
      }

      cpu_enable_interrupts();
      net_poll();
      {
        unsigned int delay;

        for (delay = 0; delay < 5000; delay++)
          __asm__ volatile("pause");
      }
      cpu_disable_interrupts();
      spin++;
    }

    result = -ETIMEDOUT;
  }

  net_socket_free(socket);
  return result;
}

int net_dns_resolve(const char *name, uint32_t *address) {
  struct net_device *device = net_default();
  uint32_t server;

  if (device == NULL)
    return -ENETUNREACH;
  server = device->dns;
  if (server == 0)
    server = NET_IPV4(10, 0, 2, 3);
  return net_dns_query(name, server, address);
}
