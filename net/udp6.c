/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/errno.h>
#include <atto/net.h>
#include <atto/string.h>

#include "net_internal.h"

#include <stddef.h>
#include <stdint.h>

int net_udp6_send(const struct net_ipv6 *source_address,
                  const struct net_ipv6 *destination, uint16_t source_port,
                  uint16_t destination_port, const void *data, size_t length) {
  uint8_t packet[NET_MAX_FRAME];
  struct net_device *device;
  struct net_ipv6 source;

  (void)source_address;

  if (data == NULL && length != 0)
    return -EINVAL;
  if (length > NET_MAX_PAYLOAD - NET_UDP_HEADER)
    return -EMSGSIZE;

  if (net_ipv6_is_loopback(destination)) {
    memset(source.bytes, 0, 16);
    source.bytes[15] = 1;
  } else {
    device = net_default();
    if (device == NULL || !device->up || !device->ipv6_enabled)
      return -ENETUNREACH;
    if (net_ipv6_is_link_local(destination))
      source = device->ipv6_link_local;
    else
      source = device->ipv6_global;
  }

  memset(packet, 0, NET_UDP_HEADER);
  net_write_be16(packet + 0, source_port);
  net_write_be16(packet + 2, destination_port);
  net_write_be16(packet + 4, (uint16_t)(NET_UDP_HEADER + length));
  net_write_be16(packet + 6, 0);
  if (length != 0)
    memcpy(packet + NET_UDP_HEADER, data, length);

  net_write_be16(packet + 6,
                 net_ipv6_upper_checksum(&source, destination, NET_IPPROTO_UDP,
                                         packet, NET_UDP_HEADER + length));
  if (net_read_be16(packet + 6) == 0)
    net_write_be16(packet + 6, 0xffff);

  return net_send_ipv6(destination, NET_IPPROTO_UDP, packet,
                       NET_UDP_HEADER + length);
}

void net_udp6_input(const struct net_ipv6 *source,
                    const struct net_ipv6 *destination, const uint8_t *packet,
                    size_t length) {
  uint16_t source_port;
  uint16_t destination_port;
  uint16_t udp_length;
  uint16_t checksum;

  if (source == NULL || destination == NULL || packet == NULL ||
      length < NET_UDP_HEADER)
    return;

  source_port = net_read_be16(packet + 0);
  destination_port = net_read_be16(packet + 2);
  udp_length = net_read_be16(packet + 4);
  if (udp_length < NET_UDP_HEADER || udp_length > length)
    return;

  checksum = net_read_be16(packet + 6);
  if (checksum == 0)
    return;
  if (net_ipv6_upper_checksum(source, destination, NET_IPPROTO_UDP, packet,
                              udp_length) != 0)
    return;

  net_udp6_receive(source, destination, source_port, destination_port,
                   packet + NET_UDP_HEADER, udp_length - NET_UDP_HEADER);
}
