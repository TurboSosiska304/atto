/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include "net_internal.h"
#include "test.h"

#include <stddef.h>
#include <stdint.h>
#include <string.h>

void test_dns_encode_simple_name(void) {
  uint8_t buf[64];
  uint8_t expected[] = {3,   'w', 'w', 'w', 7,   'e', 'x', 'a', 'm',
                        'p', 'l', 'e', 3,   'c', 'o', 'm', 0};
  size_t len = net_dns_encode_name(buf, sizeof(buf), "www.example.com");

  TEST_ASSERT_EQ_UINT(sizeof(expected), len);
  TEST_ASSERT_EQ_MEM(expected, buf, sizeof(expected));
}

void test_dns_encode_rejects_invalid_names(void) {
  uint8_t buf[64];
  char long_label[80];
  char long_name[300];

  memset(long_label, 'a', sizeof(long_label) - 1);
  long_label[sizeof(long_label) - 1] = '\0';
  memset(long_name, 'b', sizeof(long_name) - 1);
  long_name[sizeof(long_name) - 1] = '\0';

  TEST_ASSERT_EQ_UINT(0, net_dns_encode_name(buf, sizeof(buf), NULL));
  TEST_ASSERT_EQ_UINT(0, net_dns_encode_name(buf, sizeof(buf), ""));
  TEST_ASSERT_EQ_UINT(0, net_dns_encode_name(buf, sizeof(buf), "bad..name"));
  TEST_ASSERT_EQ_UINT(0, net_dns_encode_name(buf, sizeof(buf), ".leading"));
  TEST_ASSERT_EQ_UINT(0, net_dns_encode_name(buf, sizeof(buf), long_label));
  TEST_ASSERT_EQ_UINT(0, net_dns_encode_name(buf, sizeof(buf), long_name));
}

void test_dns_encode_respects_buffer_size(void) {
  uint8_t buf[5];

  /* "a.bc" encodes to 6 bytes (1,a,2,b,c,0) so 5 bytes is too small. */
  TEST_ASSERT_EQ_UINT(0, net_dns_encode_name(buf, sizeof(buf), "a.bc"));
}

void test_dns_skip_name_plain_and_compressed(void) {
  uint8_t plain[] = {3, 'f', 'o', 'o', 3, 'b', 'a', 'r', 0, 0x12};
  uint8_t pkt[] = {0, 0, 0, 0,   0,   0,   0, 0,    0,   0,
                   0, 0, 3, 'f', 'o', 'o', 0, 0xc0, 0x0c};

  TEST_ASSERT_EQ_UINT(9, net_dns_skip_name(plain, sizeof(plain), 0));
  TEST_ASSERT_EQ_UINT(17, net_dns_skip_name(pkt, sizeof(pkt), 12));
  TEST_ASSERT_EQ_UINT(19, net_dns_skip_name(pkt, sizeof(pkt), 17));
}

void test_dns_skip_name_rejects_malformed(void) {
  uint8_t truncated[] = {3, 'f', 'o', 'o', 3, 'b', 'a'};
  uint8_t bad_ptr[] = {0xc0};
  uint8_t bad_label[] = {0x40};

  TEST_ASSERT_EQ_UINT(0, net_dns_skip_name(truncated, sizeof(truncated), 0));
  TEST_ASSERT_EQ_UINT(0, net_dns_skip_name(bad_ptr, sizeof(bad_ptr), 0));
  TEST_ASSERT_EQ_UINT(0, net_dns_skip_name(bad_label, sizeof(bad_label), 0));
}

void test_dns_name_equals_plain(void) {
  uint8_t pkt[] = {7, 'e', 'x', 'a', 'm', 'p', 'l', 'e', 3, 'c', 'o', 'm', 0};

  TEST_ASSERT(net_dns_name_equals(pkt, sizeof(pkt), 0, "example.com"));
  TEST_ASSERT(!net_dns_name_equals(pkt, sizeof(pkt), 0, "example.org"));
  TEST_ASSERT(!net_dns_name_equals(pkt, sizeof(pkt), 0, "example.co"));
}

void test_dns_name_equals_compressed_pointer(void) {
  uint8_t pkt[32];
  size_t off = 12;

  memset(pkt, 0, sizeof(pkt));
  off += net_dns_encode_name(pkt + off, sizeof(pkt) - off, "example.com");
  pkt[off++] = 0xc0;
  pkt[off++] = 12;

  TEST_ASSERT(net_dns_name_equals(pkt, off, 12, "example.com"));
  TEST_ASSERT(net_dns_name_equals(pkt, off, 25, "example.com"));
  TEST_ASSERT(!net_dns_name_equals(pkt, off, 25, "other.com"));
}

void test_dns_name_equals_rejects_truncated(void) {
  uint8_t pkt[] = {3, 'f', 'o', 'o', 0};

  TEST_ASSERT(!net_dns_name_equals(pkt, 2, 0, "foo"));
}
