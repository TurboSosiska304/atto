/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/cpu.h>
#include <atto/errno.h>
#include <atto/net.h>
#include <atto/printk.h>
#include <atto/socket.h>
#include <atto/string.h>

#include "net_internal.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define DHCP_SERVER_PORT 67
#define DHCP_CLIENT_PORT 68
#define DHCP_MAGIC_COOKIE 0x63825363U
#define DHCP_OPTION_END 255
#define DHCP_OPTION_SUBNET 1
#define DHCP_OPTION_ROUTER 3
#define DHCP_OPTION_DNS 6
#define DHCP_OPTION_REQUESTED_IP 50
#define DHCP_OPTION_LEASE 51
#define DHCP_OPTION_MESSAGE_TYPE 53
#define DHCP_OPTION_SERVER_ID 54
#define DHCP_OPTION_PARAM_REQUEST 55

#define DHCP_DISCOVER 1
#define DHCP_OFFER 2
#define DHCP_REQUEST 3
#define DHCP_ACK 5
#define DHCP_NAK 6

#define DHCP_FIXED_SIZE 236
#define DHCP_MAX_OPTIONS 128
#define DHCP_PACKET_SIZE (DHCP_FIXED_SIZE + 4 + DHCP_MAX_OPTIONS)

struct dhcp_lease {
  uint32_t ip;
  uint32_t netmask;
  uint32_t gateway;
  uint32_t dns;
  uint32_t server_id;
  uint32_t lease_time;
};

static uint32_t read_be32_buf(const uint8_t *data) {
  return net_read_be32(data);
}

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

static size_t build_dhcp(uint8_t *packet, uint32_t xid, uint8_t message_type,
                         const uint8_t mac[NET_MAC_SIZE], uint32_t requested_ip,
                         uint32_t server_id) {
  uint8_t options[DHCP_MAX_OPTIONS];
  size_t options_size = 0;
  static const uint8_t params[] = {DHCP_OPTION_SUBNET, DHCP_OPTION_ROUTER,
                                   DHCP_OPTION_DNS, DHCP_OPTION_LEASE};

  memset(packet, 0, DHCP_PACKET_SIZE);
  packet[0] = 1;
  packet[1] = 1;
  packet[2] = 6;
  net_write_be32(packet + 4, xid);
  net_write_be16(packet + 8, 0);
  net_write_be16(packet + 10, 0x8000);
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

static bool parse_dhcp(const uint8_t *packet, size_t length, uint32_t xid,
                       uint8_t expected_type, struct dhcp_lease *lease) {
  size_t offset;
  uint8_t message_type = 0;

  if (packet == NULL || lease == NULL || length < DHCP_FIXED_SIZE + 4)
    return false;
  if (packet[0] != 2 || packet[1] != 1 || packet[2] != 6)
    return false;
  if (read_be32_buf(packet + 4) != xid)
    return false;
  if (read_be32_buf(packet + DHCP_FIXED_SIZE) != DHCP_MAGIC_COOKIE)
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
      message_type = packet[offset];
    else if (code == DHCP_OPTION_SUBNET && len == 4)
      memcpy(&lease->netmask, packet + offset, 4);
    else if (code == DHCP_OPTION_ROUTER && len >= 4)
      memcpy(&lease->gateway, packet + offset, 4);
    else if (code == DHCP_OPTION_DNS && len >= 4)
      memcpy(&lease->dns, packet + offset, 4);
    else if (code == DHCP_OPTION_SERVER_ID && len == 4)
      memcpy(&lease->server_id, packet + offset, 4);
    else if (code == DHCP_OPTION_LEASE && len == 4)
      lease->lease_time = read_be32_buf(packet + offset);

    offset += len;
  }

  if (message_type != expected_type)
    return false;
  if (lease->ip == 0)
    return false;
  if (lease->netmask == 0)
    lease->netmask = NET_IPV4(255, 255, 255, 0);
  return true;
}

static void dhcp_delay(void) {
  unsigned int i;

  for (i = 0; i < 5000; i++)
    __asm__ volatile("pause");
}

static int dhcp_exchange(struct net_socket *socket, struct net_device *device,
                         uint32_t xid, uint8_t send_type, uint8_t expect_type,
                         uint32_t requested_ip, uint32_t server_id,
                         struct dhcp_lease *lease) {
  uint8_t packet[DHCP_PACKET_SIZE];
  uint8_t reply[NET_MAX_PAYLOAD];
  size_t length;
  unsigned int spin = 0;
  unsigned int next_send = 0;
  const unsigned int limit = 5000;

  length =
      build_dhcp(packet, xid, send_type, device->mac, requested_ip, server_id);

  while (spin < limit) {
    if (spin >= next_send) {
      (void)net_udp_send_from(0, NET_IPV4(255, 255, 255, 255), DHCP_CLIENT_PORT,
                              DHCP_SERVER_PORT, packet, length);
      next_send = spin + 250;
    }

    for (;;) {
      int family = 0;
      uint32_t source = 0;
      uint16_t source_port = 0;
      int result = net_socket_recvfrom(socket, reply, sizeof(reply), &family,
                                       &source, &source_port);

      (void)family;
      (void)source;
      (void)source_port;
      if (result == -EAGAIN)
        break;
      if (result < 0)
        return result;
      if (parse_dhcp(reply, (size_t)result, xid, expect_type, lease))
        return 0;
    }

    cpu_enable_interrupts();
    net_poll();
    dhcp_delay();
    cpu_disable_interrupts();
    spin++;
  }

  return -ETIMEDOUT;
}

int net_dhcp_configure(struct net_device *device, uint32_t *ip,
                       uint32_t *netmask, uint32_t *gateway, uint32_t *dns) {
  struct net_socket *socket;
  struct dhcp_lease offer;
  struct dhcp_lease ack;
  uint32_t xid;
  int result;

  if (device == NULL)
    device = net_default();
  if (device == NULL || strcmp(device->name, "lo") == 0)
    return -ENODEV;

  socket = net_socket_alloc(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
  if (socket == NULL)
    return -ENOMEM;

  result = net_socket_bind(socket, AF_INET, NULL, DHCP_CLIENT_PORT);
  if (result < 0) {
    net_socket_free(socket);
    return result;
  }

  xid = ((uint32_t)device->mac[2] << 24) ^ ((uint32_t)device->mac[3] << 16) ^
        ((uint32_t)device->mac[4] << 8) ^ (uint32_t)device->mac[5] ^
        0x6174746fU;

  result = dhcp_exchange(socket, device, xid, DHCP_DISCOVER, DHCP_OFFER, 0, 0,
                         &offer);
  if (result < 0) {
    net_socket_free(socket);
    return result;
  }

  result = dhcp_exchange(socket, device, xid, DHCP_REQUEST, DHCP_ACK, offer.ip,
                         offer.server_id, &ack);
  net_socket_free(socket);
  if (result < 0)
    return result;

  if (ack.dns == 0)
    ack.dns = offer.dns;
  if (ack.gateway == 0)
    ack.gateway = offer.gateway;
  if (ack.netmask == 0)
    ack.netmask = offer.netmask;
  if (ack.dns == 0)
    ack.dns = NET_IPV4(10, 0, 2, 3);

  net_configure(device, ack.ip, ack.netmask, ack.gateway, ack.dns);
  if (ip != NULL)
    *ip = ack.ip;
  if (netmask != NULL)
    *netmask = ack.netmask;
  if (gateway != NULL)
    *gateway = ack.gateway;
  if (dns != NULL)
    *dns = ack.dns;
  return 0;
}
