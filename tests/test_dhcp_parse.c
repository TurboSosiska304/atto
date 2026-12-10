/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include "net_internal.h"
#include "test.h"

#include <stddef.h>
#include <stdint.h>
#include <string.h>

static void fill_mac(uint8_t mac[NET_MAC_SIZE]) {
  mac[0] = 0x52;
  mac[1] = 0x54;
  mac[2] = 0x00;
  mac[3] = 0x12;
  mac[4] = 0x34;
  mac[5] = 0x56;
}

void test_dhcp_build_discover_layout(void) {
  uint8_t packet[DHCP_PACKET_SIZE];
  uint8_t mac[NET_MAC_SIZE];
  size_t len;

  fill_mac(mac);
  len = net_dhcp_build(packet, 0x10203040U, DHCP_DISCOVER, mac, 0, 0, 0, true);

  TEST_ASSERT(len > DHCP_FIXED_SIZE + 4);
  TEST_ASSERT_EQ_UINT(1, packet[0]);
  TEST_ASSERT_EQ_UINT(1, packet[1]);
  TEST_ASSERT_EQ_UINT(6, packet[2]);
  TEST_ASSERT_EQ_UINT(0x10, packet[4]);
  TEST_ASSERT_EQ_UINT(0x20, packet[5]);
  TEST_ASSERT_EQ_UINT(0x30, packet[6]);
  TEST_ASSERT_EQ_UINT(0x40, packet[7]);
  TEST_ASSERT_EQ_UINT(0x80, packet[10]);
  TEST_ASSERT_EQ_UINT(0x00, packet[11]);
  TEST_ASSERT_EQ_MEM(mac, packet + 28, NET_MAC_SIZE);
  TEST_ASSERT_EQ_UINT(0x63, packet[DHCP_FIXED_SIZE + 0]);
  TEST_ASSERT_EQ_UINT(0x82, packet[DHCP_FIXED_SIZE + 1]);
  TEST_ASSERT_EQ_UINT(0x53, packet[DHCP_FIXED_SIZE + 2]);
  TEST_ASSERT_EQ_UINT(0x63, packet[DHCP_FIXED_SIZE + 3]);
  TEST_ASSERT_EQ_UINT(DHCP_OPTION_MESSAGE_TYPE, packet[DHCP_FIXED_SIZE + 4]);
  TEST_ASSERT_EQ_UINT(1, packet[DHCP_FIXED_SIZE + 5]);
  TEST_ASSERT_EQ_UINT(DHCP_DISCOVER, packet[DHCP_FIXED_SIZE + 6]);
}

void test_dhcp_parse_offer(void) {
  uint8_t packet[DHCP_PACKET_SIZE];
  struct net_dhcp_lease lease;
  uint8_t type = 0;
  size_t off;

  memset(packet, 0, sizeof(packet));
  packet[0] = 2;
  packet[1] = 1;
  packet[2] = 6;
  net_write_be32(packet + 4, 0x99U);
  memcpy(packet + 16, &(uint32_t){NET_IPV4(10, 0, 2, 15)}, 4);
  net_write_be32(packet + DHCP_FIXED_SIZE, DHCP_MAGIC_COOKIE);
  off = DHCP_FIXED_SIZE + 4;
  packet[off++] = DHCP_OPTION_MESSAGE_TYPE;
  packet[off++] = 1;
  packet[off++] = DHCP_OFFER;
  packet[off++] = DHCP_OPTION_SUBNET;
  packet[off++] = 4;
  memcpy(packet + off, &(uint32_t){NET_IPV4(255, 255, 255, 0)}, 4);
  off += 4;
  packet[off++] = DHCP_OPTION_ROUTER;
  packet[off++] = 4;
  memcpy(packet + off, &(uint32_t){NET_IPV4(10, 0, 2, 2)}, 4);
  off += 4;
  packet[off++] = DHCP_OPTION_DNS;
  packet[off++] = 4;
  memcpy(packet + off, &(uint32_t){NET_IPV4(10, 0, 2, 3)}, 4);
  off += 4;
  packet[off++] = DHCP_OPTION_SERVER_ID;
  packet[off++] = 4;
  memcpy(packet + off, &(uint32_t){NET_IPV4(10, 0, 2, 2)}, 4);
  off += 4;
  packet[off++] = DHCP_OPTION_LEASE;
  packet[off++] = 4;
  net_write_be32(packet + off, 3600);
  off += 4;
  packet[off++] = DHCP_OPTION_END;

  TEST_ASSERT(net_dhcp_parse(packet, off, 0x99U, &lease, &type));
  TEST_ASSERT_EQ_UINT(DHCP_OFFER, type);
  TEST_ASSERT_EQ_UINT(NET_IPV4(10, 0, 2, 15), lease.ip);
  TEST_ASSERT_EQ_UINT(NET_IPV4(255, 255, 255, 0), lease.netmask);
  TEST_ASSERT_EQ_UINT(NET_IPV4(10, 0, 2, 2), lease.gateway);
  TEST_ASSERT_EQ_UINT(NET_IPV4(10, 0, 2, 3), lease.dns);
  TEST_ASSERT_EQ_UINT(NET_IPV4(10, 0, 2, 2), lease.server_id);
  TEST_ASSERT_EQ_UINT(3600, lease.lease_time);
}

void test_dhcp_parse_rejects_bad_packets(void) {
  uint8_t packet[DHCP_PACKET_SIZE];
  struct net_dhcp_lease lease;
  uint8_t type = 0;
  uint8_t mac[NET_MAC_SIZE];
  size_t len;

  fill_mac(mac);
  len = net_dhcp_build(packet, 0x55U, DHCP_OFFER, mac, 0, 0, 0, false);
  packet[0] = 1; /* wrong op */
  TEST_ASSERT(!net_dhcp_parse(packet, len, 0x55U, &lease, &type));

  len = net_dhcp_build(packet, 0x55U, DHCP_OFFER, mac, 0, 0, 0, false);
  packet[DHCP_FIXED_SIZE] = 0; /* bad magic */
  TEST_ASSERT(!net_dhcp_parse(packet, len, 0x55U, &lease, &type));

  len = net_dhcp_build(packet, 0x55U, DHCP_OFFER, mac, 0, 0, 0, false);
  TEST_ASSERT(!net_dhcp_parse(packet, len, 0x66U, &lease, &type));
}

void test_dhcp_parse_rejects_truncated_option(void) {
  uint8_t packet[DHCP_PACKET_SIZE];
  struct net_dhcp_lease lease;
  uint8_t type = 0;
  size_t off;

  memset(packet, 0, sizeof(packet));
  packet[0] = 2;
  packet[1] = 1;
  packet[2] = 6;
  net_write_be32(packet + 4, 0x77U);
  net_write_be32(packet + DHCP_FIXED_SIZE, DHCP_MAGIC_COOKIE);
  off = DHCP_FIXED_SIZE + 4;
  packet[off++] = DHCP_OPTION_MESSAGE_TYPE;
  packet[off++] = 1;
  packet[off++] = DHCP_ACK;
  packet[off++] = DHCP_OPTION_ROUTER;
  packet[off++] = 4;
  packet[off++] = 10; /* truncated: says 4 bytes but only 1 present */

  TEST_ASSERT(!net_dhcp_parse(packet, off, 0x77U, &lease, &type));
}
