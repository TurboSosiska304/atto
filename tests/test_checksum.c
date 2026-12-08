/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include "test.h"

#include <stddef.h>
#include <stdint.h>

uint16_t net_checksum(const void *data, size_t length);
uint16_t net_checksum_parts(const void *first, size_t first_length,
                            const void *second, size_t second_length);

void test_checksum_empty(void) {
  TEST_ASSERT_EQ_UINT(0xffff, net_checksum(NULL, 0));
}

void test_checksum_known(void) {
  /* IPv4 header example: checksum field zeroed, result should complement. */
  uint8_t hdr[20] = {
      0x45, 0x00, 0x00, 0x3c, /* ver/ihl, tos, total length */
      0x1c, 0x46, 0x40, 0x00, /* id, flags/frag */
      0x40, 0x06, 0x00, 0x00, /* ttl, proto(tcp), checksum=0 */
      0xac, 0x10, 0x0a, 0x63, /* src 172.16.10.99 */
      0xac, 0x10, 0x0a, 0x0c  /* dst 172.16.10.12 */
  };
  uint16_t sum = net_checksum(hdr, sizeof(hdr));

  TEST_ASSERT_EQ_UINT(0xb1e6, sum);
  /* A packet with a valid checksum should sum to 0xffff (or 0). */
  hdr[10] = (uint8_t)(sum >> 8);
  hdr[11] = (uint8_t)(sum & 0xff);
  TEST_ASSERT_EQ_UINT(0, net_checksum(hdr, sizeof(hdr)));
}

void test_checksum_odd_length(void) {
  uint8_t data[3] = {0x01, 0x02, 0x03};
  uint16_t sum = net_checksum(data, sizeof(data));
  uint8_t with_zero[4] = {0x01, 0x02, 0x03, 0x00};

  TEST_ASSERT_EQ_UINT(net_checksum(with_zero, sizeof(with_zero)), sum);
}

void test_checksum_parts_match_contiguous(void) {
  uint8_t buf[] = {0x45, 0x00, 0x00, 0x54, 0x12, 0x34, 0x00};
  uint16_t whole = net_checksum(buf, sizeof(buf));
  uint16_t parts = net_checksum_parts(buf, 3, buf + 3, sizeof(buf) - 3);

  TEST_ASSERT_EQ_UINT(whole, parts);
}
