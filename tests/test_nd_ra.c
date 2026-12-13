/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include "net_internal.h"
#include "test.h"

#include <stdint.h>
#include <string.h>

static void write_u16(uint8_t *p, uint16_t v) {
  p[0] = (uint8_t)(v >> 8);
  p[1] = (uint8_t)v;
}

static void write_u32(uint8_t *p, uint32_t v) {
  p[0] = (uint8_t)(v >> 24);
  p[1] = (uint8_t)(v >> 16);
  p[2] = (uint8_t)(v >> 8);
  p[3] = (uint8_t)v;
}

void test_nd_parse_ra_prefix_and_rdnss(void) {
  uint8_t pkt[128];
  struct net_ra_info info;
  uint8_t prefix[16] = {0x20, 0x01, 0x0d, 0xb8, 0, 0, 0, 0,
                        0,    0,    0,    0,    0, 0, 0, 0};
  uint8_t dns[16] = {0x20, 0x01, 0x48, 0x60, 0x48, 0x60, 0, 0,
                     0,    0,    0,    0,    0,    0,    0, 0x88};

  memset(pkt, 0, sizeof(pkt));
  pkt[0] = 134;
  pkt[4] = 64;
  pkt[5] = 0x40; /* O flag */
  write_u16(pkt + 6, 1800);
  write_u32(pkt + 8, 1000);
  write_u32(pkt + 12, 500);

  /* Prefix option at offset 16 */
  pkt[16] = 3;
  pkt[17] = 4;
  pkt[18] = 64;
  pkt[19] = 0xc0; /* on-link + autonomous */
  write_u32(pkt + 20, 3600);
  write_u32(pkt + 24, 1800);
  memcpy(pkt + 32, prefix, 16);

  /* RDNSS option at offset 48 */
  pkt[48] = 25;
  pkt[49] = 3;
  write_u32(pkt + 52, 600);
  memcpy(pkt + 56, dns, 16);

  TEST_ASSERT_EQ_INT(0, net_nd_parse_ra(pkt, 72, &info));
  TEST_ASSERT_EQ_UINT(64, info.cur_hop_limit);
  TEST_ASSERT(!info.managed);
  TEST_ASSERT(info.other);
  TEST_ASSERT_EQ_UINT(1800, info.router_lifetime);
  TEST_ASSERT(info.has_prefix);
  TEST_ASSERT(info.prefix_on_link);
  TEST_ASSERT(info.prefix_autonomous);
  TEST_ASSERT_EQ_UINT(64, info.prefix_len);
  TEST_ASSERT_EQ_UINT(3600, info.prefix_valid_lifetime);
  TEST_ASSERT_EQ_MEM(prefix, info.prefix.bytes, 16);
  TEST_ASSERT(info.has_rdnss);
  TEST_ASSERT_EQ_MEM(dns, info.rdnss.bytes, 16);
}

void test_nd_parse_ra_rejects_malformed(void) {
  uint8_t pkt[32];
  struct net_ra_info info;

  memset(pkt, 0, sizeof(pkt));
  pkt[0] = 134;
  TEST_ASSERT_EQ_INT(-1, net_nd_parse_ra(pkt, 8, &info));

  /* Bad option length 0 */
  memset(pkt, 0, sizeof(pkt));
  pkt[0] = 134;
  pkt[16] = 3;
  pkt[17] = 0;
  TEST_ASSERT_EQ_INT(-1, net_nd_parse_ra(pkt, 24, &info));
}
