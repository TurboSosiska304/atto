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

static size_t build_query(uint8_t *buf, size_t cap, uint16_t id,
                          const char *name, uint16_t qtype) {
  size_t name_len;
  size_t len;

  memset(buf, 0, cap);
  write_u16(buf + 0, id);
  write_u16(buf + 2, 0x0100);
  write_u16(buf + 4, 1);
  name_len = net_dns_encode_name(buf + 12, cap - 12 - 4, name);
  len = 12 + name_len;
  write_u16(buf + len, qtype);
  write_u16(buf + len + 2, 1);
  return len + 4;
}

static size_t append_aaaa_answer(uint8_t *buf, size_t len,
                                 const uint8_t addr[16]) {
  buf[len++] = 0xc0;
  buf[len++] = 0x0c;
  write_u16(buf + len, 28);
  len += 2;
  write_u16(buf + len, 1);
  len += 2;
  write_u16(buf + len, 0);
  write_u16(buf + len + 2, 60);
  len += 4;
  write_u16(buf + len, 16);
  len += 2;
  memcpy(buf + len, addr, 16);
  return len + 16;
}

void test_dns_parse_aaaa_response_ok(void) {
  uint8_t pkt[512];
  uint8_t addr[16] = {0x20, 0x01, 0x0d, 0xb8, 0, 0, 0, 0,
                      0,    0,    0,    0,    0, 0, 0, 1};
  struct net_ipv6 out;
  size_t len = build_query(pkt, sizeof(pkt), 0x1234, "example.com", 28);

  write_u16(pkt + 2, 0x8180);
  write_u16(pkt + 6, 1);
  len = append_aaaa_answer(pkt, len, addr);

  memset(&out, 0, sizeof(out));
  TEST_ASSERT_EQ_INT(
      0, net_dns_parse_aaaa_response(pkt, len, 0x1234, "example.com", &out));
  TEST_ASSERT_EQ_MEM(addr, out.bytes, 16);
}

void test_dns_parse_aaaa_response_multiple_answers(void) {
  uint8_t pkt[512];
  uint8_t a_addr[4] = {1, 2, 3, 4};
  uint8_t aaaa[16] = {0xfe, 0x80, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1};
  struct net_ipv6 out;
  size_t len = build_query(pkt, sizeof(pkt), 0x2222, "host.test", 28);

  write_u16(pkt + 2, 0x8180);
  write_u16(pkt + 6, 2);
  /* First answer: A (should be skipped) */
  pkt[len++] = 0xc0;
  pkt[len++] = 0x0c;
  write_u16(pkt + len, 1);
  len += 2;
  write_u16(pkt + len, 1);
  len += 2;
  write_u16(pkt + len, 0);
  write_u16(pkt + len + 2, 60);
  len += 4;
  write_u16(pkt + len, 4);
  len += 2;
  memcpy(pkt + len, a_addr, 4);
  len += 4;
  /* Second: AAAA */
  len = append_aaaa_answer(pkt, len, aaaa);

  memset(&out, 0, sizeof(out));
  TEST_ASSERT_EQ_INT(
      0, net_dns_parse_aaaa_response(pkt, len, 0x2222, "host.test", &out));
  TEST_ASSERT_EQ_MEM(aaaa, out.bytes, 16);
}

void test_dns_parse_aaaa_response_truncated_and_malformed(void) {
  uint8_t pkt[512];
  uint8_t addr[16] = {0x20, 0x01, 0x0d, 0xb8, 0, 0, 0, 0,
                      0,    0,    0,    0,    0, 0, 0, 1};
  struct net_ipv6 out;
  size_t len = build_query(pkt, sizeof(pkt), 0x3333, "example.com", 28);

  write_u16(pkt + 2, 0x8180);
  write_u16(pkt + 6, 1);
  len = append_aaaa_answer(pkt, len, addr);

  memset(&out, 0, sizeof(out));
  /* Truncated answer */
  TEST_ASSERT_EQ_INT(-1, net_dns_parse_aaaa_response(pkt, len - 2, 0x3333,
                                                     "example.com", &out));
  /* Bad id */
  TEST_ASSERT_EQ_INT(
      -1, net_dns_parse_aaaa_response(pkt, len, 0x9999, "example.com", &out));
  /* NXDOMAIN */
  write_u16(pkt + 2, 0x8183);
  TEST_ASSERT_EQ_INT(
      -2, net_dns_parse_aaaa_response(pkt, len, 0x3333, "example.com", &out));
  /* Not a response */
  write_u16(pkt + 2, 0x0100);
  TEST_ASSERT_EQ_INT(
      -1, net_dns_parse_aaaa_response(pkt, len, 0x3333, "example.com", &out));
}

void test_dns_parse_aaaa_response_no_aaaa(void) {
  uint8_t pkt[512];
  struct net_ipv6 out;
  size_t len = build_query(pkt, sizeof(pkt), 0x4444, "example.com", 28);

  write_u16(pkt + 2, 0x8180);
  write_u16(pkt + 6, 0);

  memset(&out, 0, sizeof(out));
  TEST_ASSERT_EQ_INT(
      -3, net_dns_parse_aaaa_response(pkt, len, 0x4444, "example.com", &out));
}
