/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/net.h>
#include <atto/string.h>

#include "net_internal.h"

#include <stddef.h>
#include <stdint.h>

#define ND_OPT_PREFIX 3
#define ND_OPT_RDNSS 25

int net_nd_parse_ra(const uint8_t *packet, size_t length,
                    struct net_ra_info *info) {
  size_t offset;

  if (packet == NULL || info == NULL || length < 16)
    return -1;
  if (packet[0] != 134)
    return -1;

  memset(info, 0, sizeof(*info));
  info->cur_hop_limit = packet[4];
  info->managed = (packet[5] & 0x80U) != 0;
  info->other = (packet[5] & 0x40U) != 0;
  info->router_lifetime = net_read_be16(packet + 6);
  info->reachable_time = net_read_be32(packet + 8);
  info->retrans_timer = net_read_be32(packet + 12);

  offset = 16;
  while (offset + 2 <= length) {
    uint8_t type = packet[offset];
    uint8_t units = packet[offset + 1];
    size_t bytes = (size_t)units * 8U;

    if (units == 0 || offset + bytes > length)
      return -1;

    if (type == ND_OPT_PREFIX && bytes >= 32) {
      uint8_t plen = packet[offset + 2];
      uint8_t flags = packet[offset + 3];

      if (plen <= 128) {
        info->prefix_len = plen;
        info->prefix_on_link = (flags & 0x80U) != 0;
        info->prefix_autonomous = (flags & 0x40U) != 0;
        info->prefix_valid_lifetime = net_read_be32(packet + offset + 4);
        info->prefix_preferred_lifetime = net_read_be32(packet + offset + 8);
        memcpy(info->prefix.bytes, packet + offset + 16, 16);
        info->has_prefix = true;
      }
    } else if (type == ND_OPT_RDNSS && bytes >= 24) {
      memcpy(info->rdnss.bytes, packet + offset + 8, 16);
      info->has_rdnss = true;
    }

    offset += bytes;
  }

  return 0;
}
