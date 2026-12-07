/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/errno.h>
#include <atto/net.h>
#include <atto/string.h>

#include "net_internal.h"

#include <stddef.h>
#include <stdint.h>

int net_udp_send(uint32_t source_address, uint32_t destination,
                 uint16_t source_port, uint16_t destination_port,
                 const void *data, size_t length) {
  uint8_t packet[NET_MAX_FRAME];

  (void)source_address;

  if (length > NET_MAX_PAYLOAD - NET_UDP_HEADER)
    return -EMSGSIZE;

  memset(packet, 0, NET_UDP_HEADER);
  net_write_be16(packet + 0, net_htons(source_port));
  net_write_be16(packet + 2, net_htons(destination_port));
  net_write_be16(packet + 4, net_htons((uint16_t)(NET_UDP_HEADER + length)));
  net_write_be16(packet + 6, 0);
  memcpy(packet + NET_UDP_HEADER, data, length);

  return net_send_ipv4(destination, NET_IPPROTO_UDP, packet,
                       NET_UDP_HEADER + length);
}

void net_udp_input(uint32_t source, uint32_t destination, const uint8_t *packet,
                   size_t length) {
  uint16_t source_port;
  uint16_t destination_port;
  uint16_t udp_length;

  if (packet == NULL || length < NET_UDP_HEADER)
    return;

  source_port = net_ntohs(net_read_be16(packet + 0));
  destination_port = net_ntohs(net_read_be16(packet + 2));
  udp_length = net_ntohs(net_read_be16(packet + 4));
  if (udp_length < NET_UDP_HEADER || udp_length > length)
    return;

  net_udp_receive(source, destination, source_port, destination_port,
                  packet + NET_UDP_HEADER, udp_length - NET_UDP_HEADER);
}
