/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/errno.h>
#include <atto/net.h>
#include <atto/string.h>

#include "net_internal.h"

#include <stddef.h>
#include <stdint.h>

int net_icmp_send(uint32_t destination, const void *data, size_t length,
                  uint16_t identifier, uint16_t sequence) {
  uint8_t packet[NET_MAX_FRAME];

  if (length > NET_MAX_PAYLOAD - NET_ICMP_HEADER)
    return -EMSGSIZE;

  memset(packet, 0, NET_ICMP_HEADER);
  packet[0] = 8;
  packet[1] = 0;
  net_write_be16(packet + 4, net_htons(identifier));
  net_write_be16(packet + 6, net_htons(sequence));
  memcpy(packet + NET_ICMP_HEADER, data, length);
  net_write_be16(packet + 2, net_checksum(packet, NET_ICMP_HEADER + length));

  return net_send_ipv4(destination, NET_IPPROTO_ICMP, packet,
                       NET_ICMP_HEADER + length);
}

void net_icmp_input(uint32_t source, uint32_t destination,
                    const uint8_t *packet, size_t length) {
  uint8_t reply[NET_MAX_FRAME];

  (void)destination;

  if (packet == NULL || length < NET_ICMP_HEADER)
    return;
  if (net_checksum(packet, length) != 0)
    return;

  if (packet[0] == 8) {
    memcpy(reply, packet, length);
    reply[0] = 0;
    net_write_be16(reply + 2, 0);
    net_write_be16(reply + 2, net_checksum(reply, length));
    (void)net_send_ipv4(source, NET_IPPROTO_ICMP, reply, length);
  } else if (packet[0] == 0) {
    net_icmp_receive(source, packet, length);
  }
}
