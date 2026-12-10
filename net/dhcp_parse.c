/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/string.h>

#include "net_internal.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

static size_t add_option_u8(uint8_t *options, size_t size, uint8_t code,
                            uint8_t value) {
  if (size + 3 > DHCP_MAX_OPTIONS)
    return size;
  options[size++] = code;
  options[size++] = 1;
  options[size++] = value;
  return size;
}

static size_t add_option_ip(uint8_t *options, size_t size, uint8_t code,
                            uint32_t value) {
  if (size + 6 > DHCP_MAX_OPTIONS)
    return size;
  options[size++] = code;
  options[size++] = 4;
  memcpy(options + size, &value, 4);
  size += 4;
  return size;
}

static size_t add_option_end(uint8_t *options, size_t size) {
  if (size + 1 > DHCP_MAX_OPTIONS)
    return size;
  options[size++] = DHCP_OPTION_END;
  return size;
}

size_t net_dhcp_build(uint8_t *packet, uint32_t xid, uint8_t message_type,
                      const uint8_t mac[NET_MAC_SIZE], uint32_t ciaddr,
                      uint32_t requested_ip, uint32_t server_id,
                      bool broadcast) {
  uint8_t options[DHCP_MAX_OPTIONS];
  size_t options_size = 0;
  static const uint8_t params[] = {DHCP_OPTION_SUBNET, DHCP_OPTION_ROUTER,
                                   DHCP_OPTION_DNS, DHCP_OPTION_LEASE};

  if (packet == NULL || mac == NULL)
    return 0;

  memset(packet, 0, DHCP_PACKET_SIZE);
  packet[0] = 1;
  packet[1] = 1;
  packet[2] = 6;
  net_write_be32(packet + 4, xid);
  net_write_be16(packet + 8, 0);
  net_write_be16(packet + 10, broadcast ? 0x8000 : 0x0000);
  memcpy(&packet[12], &ciaddr, sizeof(ciaddr));
  memcpy(packet + 28, mac, NET_MAC_SIZE);

  net_write_be32(packet + DHCP_FIXED_SIZE, DHCP_MAGIC_COOKIE);
  options_size = add_option_u8(options, options_size, DHCP_OPTION_MESSAGE_TYPE,
                               message_type);
  if (requested_ip != 0)
    options_size = add_option_ip(options, options_size,
                                 DHCP_OPTION_REQUESTED_IP, requested_ip);
  if (server_id != 0)
    options_size =
        add_option_ip(options, options_size, DHCP_OPTION_SERVER_ID, server_id);
  if (options_size + 2 + sizeof(params) <= DHCP_MAX_OPTIONS) {
    options[options_size++] = DHCP_OPTION_PARAM_REQUEST;
    options[options_size++] = (uint8_t)sizeof(params);
    memcpy(options + options_size, params, sizeof(params));
    options_size += sizeof(params);
  }
  options_size = add_option_end(options, options_size);
  memcpy(packet + DHCP_FIXED_SIZE + 4, options, options_size);
  return DHCP_FIXED_SIZE + 4 + options_size;
}

bool net_dhcp_parse(const uint8_t *packet, size_t length, uint32_t xid,
                    struct net_dhcp_lease *lease, uint8_t *message_type) {
  size_t offset;
  uint8_t type = 0;

  if (packet == NULL || lease == NULL || length < DHCP_FIXED_SIZE + 4)
    return false;
  if (packet[0] != 2 || packet[1] != 1 || packet[2] != 6)
    return false;
  if (net_read_be32(packet + 4) != xid)
    return false;
  if (net_read_be32(packet + DHCP_FIXED_SIZE) != DHCP_MAGIC_COOKIE)
    return false;

  memset(lease, 0, sizeof(*lease));
  memcpy(&lease->ip, packet + 16, 4);

  offset = DHCP_FIXED_SIZE + 4;
  while (offset < length) {
    uint8_t code = packet[offset++];
    uint8_t len;

    if (code == 0)
      continue;
    if (code == DHCP_OPTION_END)
      break;
    if (offset >= length)
      return false;
    len = packet[offset++];
    if (offset + len > length)
      return false;

    if (code == DHCP_OPTION_MESSAGE_TYPE && len == 1)
      type = packet[offset];
    else if (code == DHCP_OPTION_SUBNET && len == 4)
      memcpy(&lease->netmask, packet + offset, 4);
    else if (code == DHCP_OPTION_ROUTER && len >= 4)
      memcpy(&lease->gateway, packet + offset, 4);
    else if (code == DHCP_OPTION_DNS && len >= 4)
      memcpy(&lease->dns, packet + offset, 4);
    else if (code == DHCP_OPTION_SERVER_ID && len == 4)
      memcpy(&lease->server_id, packet + offset, 4);
    else if (code == DHCP_OPTION_LEASE && len == 4)
      lease->lease_time = net_read_be32(packet + offset);

    offset += len;
  }

  if (type == 0)
    return false;
  if (message_type != NULL)
    *message_type = type;
  return true;
}
