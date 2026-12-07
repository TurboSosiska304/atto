/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/errno.h>
#include <atto/net.h>
#include <atto/string.h>

#include "net_internal.h"

#include <stddef.h>
#include <stdint.h>

static void build_udp(uint8_t *packet, uint16_t source_port,
                      uint16_t destination_port, const void *data,
                      size_t length) {
  memset(packet, 0, NET_UDP_HEADER);
  net_write_be16(packet + 0, source_port);
  net_write_be16(packet + 2, destination_port);
  net_write_be16(packet + 4, (uint16_t)(NET_UDP_HEADER + length));
  net_write_be16(packet + 6, 0);
  memcpy(packet + NET_UDP_HEADER, data, length);
}

int net_udp_send(uint32_t source_address, uint32_t destination,
                 uint16_t source_port, uint16_t destination_port,
                 const void *data, size_t length) {
  uint8_t packet[NET_MAX_FRAME];

  (void)source_address;

  if (length > NET_MAX_PAYLOAD - NET_UDP_HEADER)
    return -EMSGSIZE;

  build_udp(packet, source_port, destination_port, data, length);
  return net_send_ipv4(destination, NET_IPPROTO_UDP, packet,
                       NET_UDP_HEADER + length);
}

int net_udp_send_from(uint32_t source_address, uint32_t destination,
                      uint16_t source_port, uint16_t destination_port,
                      const void *data, size_t length) {
  static const uint8_t broadcast_mac[NET_MAC_SIZE] = {0xff, 0xff, 0xff,
                                                      0xff, 0xff, 0xff};
  uint8_t packet[NET_MAX_FRAME];
  struct net_device *device;

  if (length > NET_MAX_PAYLOAD - NET_UDP_HEADER)
    return -EMSGSIZE;

  build_udp(packet, source_port, destination_port, data, length);

  if (destination == NET_IPV4(255, 255, 255, 255)) {
    device = net_default();
    if (device == NULL || strcmp(device->name, "lo") == 0)
      return -ENETUNREACH;
    return net_send_ipv4_from(device, source_address, destination,
                              broadcast_mac, NET_IPPROTO_UDP, packet,
                              NET_UDP_HEADER + length);
  }

  device = net_default();
  if (device == NULL)
    return -ENETUNREACH;
  return net_send_ipv4_from(device, source_address, destination, NULL,
                            NET_IPPROTO_UDP, packet, NET_UDP_HEADER + length);
}

void net_udp_input(uint32_t source, uint32_t destination, const uint8_t *packet,
                   size_t length) {
  uint16_t source_port;
  uint16_t destination_port;
  uint16_t udp_length;

  if (packet == NULL || length < NET_UDP_HEADER)
    return;

  source_port = net_read_be16(packet + 0);
  destination_port = net_read_be16(packet + 2);
  udp_length = net_read_be16(packet + 4);
  if (udp_length < NET_UDP_HEADER || udp_length > length)
    return;

  net_udp_receive(source, destination, source_port, destination_port,
                  packet + NET_UDP_HEADER, udp_length - NET_UDP_HEADER);
}
