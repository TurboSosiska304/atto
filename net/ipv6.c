/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/errno.h>
#include <atto/net.h>
#include <atto/string.h>

#include "net_internal.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

void net_ipv6_make_link_local(struct net_ipv6 *address,
                              const uint8_t mac[NET_MAC_SIZE]) {
  size_t index;

  for (index = 0; index < 16; index++)
    address->bytes[index] = 0;

  address->bytes[0] = 0xfe;
  address->bytes[1] = 0x80;
  address->bytes[8] = (uint8_t)(mac[0] ^ 0x02U);
  address->bytes[9] = mac[1];
  address->bytes[10] = mac[2];
  address->bytes[11] = 0xff;
  address->bytes[12] = 0xfe;
  address->bytes[13] = mac[3];
  address->bytes[14] = mac[4];
  address->bytes[15] = mac[5];
}

void net_ipv6_solicited_node(const struct net_ipv6 *address,
                             struct net_ipv6 *multicast) {
  size_t index;

  for (index = 0; index < 16; index++)
    multicast->bytes[index] = 0;
  multicast->bytes[0] = 0xff;
  multicast->bytes[1] = 0x02;
  multicast->bytes[11] = 0x01;
  multicast->bytes[12] = 0xff;
  multicast->bytes[13] = address->bytes[13];
  multicast->bytes[14] = address->bytes[14];
  multicast->bytes[15] = address->bytes[15];
}

static void append_char(char *buffer, size_t size, size_t *position,
                        char value) {
  if (*position + 1 < size)
    buffer[(*position)++] = value;
}

static void format_group(uint16_t value, char *buffer, size_t size,
                         size_t *position) {
  char digits[4];
  size_t count = 0;
  size_t index;

  if (value == 0) {
    append_char(buffer, size, position, '0');
    return;
  }

  while (value != 0 && count < 4) {
    uint16_t nibble = (uint16_t)(value & 0x000fU);

    if (nibble < 10)
      digits[count++] = (char)('0' + nibble);
    else
      digits[count++] = (char)('a' + (nibble - 10));
    value = (uint16_t)(value >> 4);
  }

  for (index = 0; index < count; index++)
    append_char(buffer, size, position, digits[count - index - 1]);
}

void net_ipv6_format(const struct net_ipv6 *address, char *buffer,
                     size_t size) {
  uint16_t groups[8];
  size_t best_start = 0;
  size_t best_len = 0;
  size_t index;
  size_t position = 0;

  if (buffer == NULL || size == 0)
    return;

  for (index = 0; index < 8; index++) {
    groups[index] = (uint16_t)((uint16_t)address->bytes[index * 2] << 8);
    groups[index] = (uint16_t)(groups[index] | address->bytes[index * 2 + 1]);
  }

  /* Compress the longest run of at least two zero groups, as RFC 5952. */
  for (index = 0; index < 8;) {
    size_t start = index;

    while (index < 8 && groups[index] == 0)
      index++;
    if (index - start > best_len) {
      best_start = start;
      best_len = index - start;
    }
    if (index == start)
      index++;
  }
  if (best_len < 2)
    best_len = 0;

  for (index = 0; index < 8;) {
    if (best_len != 0 && index == best_start) {
      append_char(buffer, size, &position, ':');
      append_char(buffer, size, &position, ':');
      index += best_len;
      continue;
    }
    if (position != 0 && buffer[position - 1] != ':')
      append_char(buffer, size, &position, ':');
    format_group(groups[index], buffer, size, &position);
    index++;
  }

  if (position == 0)
    append_char(buffer, size, &position, '0');
  if (position >= size)
    position = size - 1;
  buffer[position] = '\0';
}

bool net_ipv6_local(const struct net_ipv6 *address) {
  struct net_device *device;

  if (net_ipv6_is_loopback(address) || net_ipv6_is_unspecified(address))
    return true;

  for (device = net_first(); device != NULL; device = net_next(device)) {
    struct net_ipv6 solicited;

    if (!device->up || !device->ipv6_enabled)
      continue;
    if (net_ipv6_equal(address, &device->ipv6_link_local) ||
        net_ipv6_equal(address, &device->ipv6_global))
      return true;
    net_ipv6_solicited_node(&device->ipv6_link_local, &solicited);
    if (net_ipv6_equal(address, &solicited))
      return true;
    net_ipv6_solicited_node(&device->ipv6_global, &solicited);
    if (net_ipv6_equal(address, &solicited))
      return true;
  }

  return false;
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

uint16_t net_ipv6_upper_checksum(const struct net_ipv6 *source,
                                 const struct net_ipv6 *destination,
                                 uint8_t next_header, const void *payload,
                                 size_t length) {
  uint8_t pseudo[40];
  const uint8_t *bytes = payload;
  uint32_t sum = 0;
  size_t index;

  memcpy(pseudo, source->bytes, 16);
  memcpy(pseudo + 16, destination->bytes, 16);
  net_write_be32(pseudo + 32, (uint32_t)length);
  pseudo[36] = 0;
  pseudo[37] = 0;
  pseudo[38] = 0;
  pseudo[39] = next_header;

  for (index = 0; index + 1 < sizeof(pseudo); index += 2)
    sum += ((uint16_t)pseudo[index] << 8) | pseudo[index + 1];
  for (index = 0; index + 1 < length; index += 2)
    sum += ((uint16_t)bytes[index] << 8) | bytes[index + 1];
  if (index < length)
    sum += (uint16_t)bytes[index] << 8;

  while ((sum >> 16) != 0)
    sum = (sum & 0xffffU) + (sum >> 16);

  return (uint16_t)~sum;
}

static bool prefix_match(const struct net_ipv6 *a, const struct net_ipv6 *b,
                         unsigned int prefix_len) {
  unsigned int full = prefix_len / 8U;
  unsigned int bits = prefix_len % 8U;
  unsigned int index;

  for (index = 0; index < full && index < 16; index++) {
    if (a->bytes[index] != b->bytes[index])
      return false;
  }
  if (bits != 0 && full < 16) {
    uint8_t mask = (uint8_t)(0xffU << (8U - bits));

    if ((a->bytes[full] & mask) != (b->bytes[full] & mask))
      return false;
  }
  return true;
}

static void select_source(const struct net_device *device,
                          const struct net_ipv6 *destination,
                          struct net_ipv6 *source) {
  if (net_ipv6_is_loopback(destination) ||
      (device != NULL && strcmp(device->name, "lo") == 0)) {
    memset(source->bytes, 0, 16);
    source->bytes[15] = 1;
    return;
  }

  if (net_ipv6_is_link_local(destination) ||
      net_ipv6_is_multicast(destination)) {
    if (device != NULL)
      *source = device->ipv6_link_local;
    else
      memset(source->bytes, 0, 16);
    return;
  }

  if (device != NULL)
    *source = device->ipv6_global;
  else
    memset(source->bytes, 0, 16);
}

int net_send_ipv6_from(struct net_device *device, const struct net_ipv6 *source,
                       const struct net_ipv6 *destination, uint8_t next_header,
                       const void *payload, size_t length) {
  uint8_t frame[NET_MAX_FRAME];
  uint8_t *ipv6 = frame + NET_ETHERNET_HEADER;
  uint8_t destination_mac[NET_MAC_SIZE];
  const struct net_ipv6 *next_hop = destination;
  size_t total;

  if (device == NULL || source == NULL || destination == NULL)
    return -ENETUNREACH;
  if (payload == NULL && length != 0)
    return -EINVAL;
  if (length > NET_MAX_PAYLOAD - NET_IPV6_HEADER)
    return -EMSGSIZE;

  if (net_ipv6_is_multicast(destination)) {
    destination_mac[0] = 0x33;
    destination_mac[1] = 0x33;
    destination_mac[2] = destination->bytes[12];
    destination_mac[3] = destination->bytes[13];
    destination_mac[4] = destination->bytes[14];
    destination_mac[5] = destination->bytes[15];
  } else {
    if (device->ipv6_prefix_len != 0 &&
        !prefix_match(destination, &device->ipv6_global,
                      device->ipv6_prefix_len) &&
        !net_ipv6_is_link_local(destination) &&
        !net_ipv6_is_unspecified(&device->ipv6_gateway))
      next_hop = &device->ipv6_gateway;

    if (!net_nd_resolve(device, next_hop, destination_mac)) {
      net_nd_request(device, next_hop);
      return -EAGAIN;
    }
  }

  total = NET_IPV6_HEADER + length;
  memset(frame, 0, NET_ETHERNET_HEADER + total);
  memcpy(frame, destination_mac, NET_MAC_SIZE);
  memcpy(frame + 6, device->mac, NET_MAC_SIZE);
  net_write_be16(frame + 12, NET_ETHERTYPE_IPV6);

  ipv6[0] = 0x60;
  net_write_be16(ipv6 + 4, (uint16_t)length);
  ipv6[6] = next_header;
  ipv6[7] = 64;
  /* RFC 4861: Neighbor Solicitation/Advertisement and Router messages must
   * use hop limit 255; receivers silently discard them otherwise. */
  if (next_header == NET_IPPROTO_ICMPV6 && payload != NULL && length != 0) {
    uint8_t type = ((const uint8_t *)payload)[0];

    if (type >= 133 && type <= 137)
      ipv6[7] = 255;
  }
  memcpy(ipv6 + 8, source->bytes, 16);
  memcpy(ipv6 + 24, destination->bytes, 16);
  if (length != 0)
    memcpy(ipv6 + NET_IPV6_HEADER, payload, length);

  if (device->ops->transmit(device, frame, NET_ETHERNET_HEADER + total) < 0)
    return -EIO;
  return 0;
}

int net_send_ipv6(const struct net_ipv6 *destination, uint8_t next_header,
                  const void *payload, size_t length) {
  struct net_device *device;
  struct net_ipv6 source;

  if (destination == NULL)
    return -EINVAL;

  if (net_ipv6_is_loopback(destination)) {
    uint8_t packet[NET_MAX_FRAME];
    struct net_device *loopback = net_loopback_device();

    if (loopback == NULL)
      return -ENETUNREACH;
    if (length > NET_MAX_PAYLOAD - NET_IPV6_HEADER)
      return -EMSGSIZE;

    memset(packet, 0, NET_IPV6_HEADER);
    packet[0] = 0x60;
    net_write_be16(packet + 4, (uint16_t)length);
    packet[6] = next_header;
    packet[7] = 64;
    memset(packet + 8, 0, 15);
    packet[8 + 15] = 1;
    memcpy(packet + 24, destination->bytes, 16);
    if (length != 0)
      memcpy(packet + NET_IPV6_HEADER, payload, length);
    net_ipv6_input(loopback, packet, NET_IPV6_HEADER + length);
    return 0;
  }

  device = net_default();
  if (device == NULL || !device->up || !device->ipv6_enabled)
    return -ENETUNREACH;

  select_source(device, destination, &source);
  return net_send_ipv6_from(device, &source, destination, next_header, payload,
                            length);
}

void net_ipv6_input(struct net_device *device, const uint8_t *packet,
                    size_t length) {
  struct net_ipv6 source;
  struct net_ipv6 destination;
  uint16_t payload_length;
  uint8_t next_header;
  size_t total;

  if (device == NULL || packet == NULL || length < NET_IPV6_HEADER)
    return;
  if ((packet[0] >> 4) != 6)
    return;

  payload_length = net_read_be16(packet + 4);
  total = (size_t)NET_IPV6_HEADER + payload_length;
  if (total > length)
    return;

  next_header = packet[6];
  memcpy(source.bytes, packet + 8, 16);
  memcpy(destination.bytes, packet + 24, 16);

  if (!net_ipv6_local(&destination))
    return;

  /* First-stage: accept only direct next headers we handle. */
  if (next_header == NET_IPPROTO_ICMPV6) {
    net_icmpv6_input(device, &source, &destination, packet + NET_IPV6_HEADER,
                     payload_length);
    return;
  }
  if (next_header == NET_IPPROTO_UDP) {
    net_udp6_input(&source, &destination, packet + NET_IPV6_HEADER,
                   payload_length);
    return;
  }
  if (next_header == NET_IPPROTO_TCP) {
    /* TCPv6 not implemented in this stage. */
    return;
  }

  /* Extension headers / unknown: drop. */
}
