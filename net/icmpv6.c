/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/errno.h>
#include <atto/net.h>
#include <atto/string.h>

#include "net_internal.h"

#include <stddef.h>
#include <stdint.h>

int net_icmpv6_send_echo(const struct net_ipv6 *destination, const void *data,
                         size_t length, uint16_t identifier,
                         uint16_t sequence) {
  uint8_t packet[NET_MAX_FRAME];
  struct net_device *device;
  struct net_ipv6 source;

  if (data == NULL && length != 0)
    return -EINVAL;
  if (length > NET_MAX_PAYLOAD - NET_ICMPV6_HEADER)
    return -EMSGSIZE;

  memset(packet, 0, NET_ICMPV6_HEADER);
  packet[0] = 128; /* Echo Request */
  packet[1] = 0;
  net_write_be16(packet + 4, identifier);
  net_write_be16(packet + 6, sequence);
  if (length != 0)
    memcpy(packet + NET_ICMPV6_HEADER, data, length);

  if (net_ipv6_is_loopback(destination)) {
    struct net_device *loopback = net_loopback_device();

    memset(source.bytes, 0, 16);
    source.bytes[15] = 1;
    net_write_be16(packet + 2, 0);
    net_write_be16(packet + 2, net_ipv6_upper_checksum(
                                   &source, destination, NET_IPPROTO_ICMPV6,
                                   packet, NET_ICMPV6_HEADER + length));
    (void)loopback;
    return net_send_ipv6(destination, NET_IPPROTO_ICMPV6, packet,
                         NET_ICMPV6_HEADER + length);
  }

  device = net_default();
  if (device == NULL || !device->up || !device->ipv6_enabled)
    return -ENETUNREACH;
  if (net_ipv6_is_link_local(destination))
    source = device->ipv6_link_local;
  else
    source = device->ipv6_global;

  net_write_be16(packet + 2, 0);
  net_write_be16(packet + 2, net_ipv6_upper_checksum(
                                 &source, destination, NET_IPPROTO_ICMPV6,
                                 packet, NET_ICMPV6_HEADER + length));
  return net_send_ipv6_from(device, &source, destination, NET_IPPROTO_ICMPV6,
                            packet, NET_ICMPV6_HEADER + length);
}

void net_icmpv6_input(struct net_device *device, const struct net_ipv6 *source,
                      const struct net_ipv6 *destination, const uint8_t *packet,
                      size_t length) {
  uint8_t type;
  uint16_t checksum;

  if (device == NULL || source == NULL || destination == NULL || packet == NULL)
    return;
  if (length < 4)
    return;

  checksum = net_ipv6_upper_checksum(source, destination, NET_IPPROTO_ICMPV6,
                                     packet, length);
  if (checksum != 0)
    return;

  type = packet[0];

  if (type == 128) {
    /* Echo Request */
    uint8_t reply[NET_MAX_FRAME];
    struct net_ipv6 reply_destination = *source;
    struct net_ipv6 reply_source = *destination;
    struct net_device *out = device;

    if (length > NET_MAX_FRAME)
      return;

    /* If request was to multicast/unspecified, pick appropriate source. */
    if (net_ipv6_is_multicast(&reply_source) ||
        net_ipv6_is_unspecified(&reply_source)) {
      if (net_ipv6_is_link_local(source))
        reply_source = device->ipv6_link_local;
      else
        reply_source = device->ipv6_global;
    }

    memcpy(reply, packet, length);
    reply[0] = 129; /* Echo Reply */
    reply[1] = 0;
    net_write_be16(reply + 2, 0);
    net_write_be16(reply + 2,
                   net_ipv6_upper_checksum(&reply_source, &reply_destination,
                                           NET_IPPROTO_ICMPV6, reply, length));

    if (net_ipv6_is_loopback(&reply_destination)) {
      net_send_ipv6(&reply_destination, NET_IPPROTO_ICMPV6, reply, length);
    } else {
      (void)net_send_ipv6_from(out, &reply_source, &reply_destination,
                               NET_IPPROTO_ICMPV6, reply, length);
    }
    return;
  }

  if (type == 129) {
    net_icmpv6_receive(source, packet, length);
    return;
  }

  if (type == 134 || type == 135 || type == 136) {
    net_nd_input(device, source, destination, packet, length);
    return;
  }

  if (type == 1 && length >= 8 + NET_IPV6_HEADER + 4) {
    /* Destination Unreachable: try to notify TCP sockets. */
    const uint8_t *inner = packet + 8;
    size_t inner_len = length - 8;
    struct net_ipv6 inner_src;
    struct net_ipv6 inner_dst;
    uint8_t inner_next;
    uint16_t inner_payload;
    uint16_t src_port;
    uint16_t dst_port;
    int err = -ENETUNREACH;

    if ((inner[0] >> 4) != 6)
      return;
    inner_payload = net_read_be16(inner + 4);
    if ((size_t)NET_IPV6_HEADER + inner_payload > inner_len)
      inner_payload = (uint16_t)(inner_len - NET_IPV6_HEADER);
    inner_next = inner[6];
    memcpy(inner_src.bytes, inner + 8, 16);
    memcpy(inner_dst.bytes, inner + 24, 16);
    if (inner_next != NET_IPPROTO_TCP)
      return;
    if (inner_len < NET_IPV6_HEADER + 4)
      return;
    src_port = net_read_be16(inner + NET_IPV6_HEADER + 0);
    dst_port = net_read_be16(inner + NET_IPV6_HEADER + 2);
    if (packet[1] == 4)
      err = -ECONNREFUSED;
    else if (packet[1] == 1)
      err = -EACCES;
    else if (packet[1] == 0)
      err = -ENETUNREACH;
    else if (packet[1] == 3)
      err = -ENETUNREACH;
    net_tcp_notify_error6(&inner_src, src_port, &inner_dst, dst_port, err);
    return;
  }
}
