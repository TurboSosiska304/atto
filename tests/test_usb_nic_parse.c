/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include "../drivers/usb/usb_nic_parse.h"
#include "test.h"

#include <string.h>

void test_usb_nic_frame_len_valid(void) {
  TEST_ASSERT(!usb_nic_frame_len_valid(0));
  TEST_ASSERT(!usb_nic_frame_len_valid(13));
  TEST_ASSERT(usb_nic_frame_len_valid(14));
  TEST_ASSERT(usb_nic_frame_len_valid(1518));
  TEST_ASSERT(!usb_nic_frame_len_valid(1519));
}

void test_usb_nic_parse_bulk_ep_desc(void) {
  uint8_t in_ep[7] = {7, 0x05, 0x81, 0x02, 0x00, 0x02, 0x00};
  uint8_t out_ep[7] = {7, 0x05, 0x02, 0x02, 0x00, 0x02, 0x00};
  uint8_t bad_attr[7] = {7, 0x05, 0x81, 0x03, 0x00, 0x02, 0x00};
  uint8_t addr = 0;
  uint16_t mps = 0;

  TEST_ASSERT(usb_nic_parse_bulk_ep_desc(in_ep, sizeof(in_ep), &addr, &mps));
  TEST_ASSERT_EQ_UINT(0x81, addr);
  TEST_ASSERT_EQ_UINT(512, mps);

  TEST_ASSERT(usb_nic_parse_bulk_ep_desc(out_ep, sizeof(out_ep), &addr, &mps));
  TEST_ASSERT_EQ_UINT(0x02, addr);

  TEST_ASSERT(
      !usb_nic_parse_bulk_ep_desc(bad_attr, sizeof(bad_attr), &addr, &mps));
  TEST_ASSERT(!usb_nic_parse_bulk_ep_desc(in_ep, 6, &addr, &mps));
}

void test_usb_nic_ax88179_parse_rx_hdr(void) {
  uint8_t buf[64];
  size_t off = 0;
  size_t len = 0;
  uint32_t pkt_hdr;
  uint32_t rx_hdr;

  memset(buf, 0, sizeof(buf));
  /* Fake packet: 0xee 0xee + 14-byte frame = 16 bytes payload, pkt_len 20. */
  buf[0] = 0xee;
  buf[1] = 0xee;
  for (size_t i = 2; i < 16; i++)
    buf[i] = (uint8_t)i;

  /* pkt_hdr at offset 24 (8-byte aligned after 16-byte packet). */
  pkt_hdr = (20U << 16);
  buf[24] = (uint8_t)(pkt_hdr & 0xffU);
  buf[25] = (uint8_t)((pkt_hdr >> 8) & 0xffU);
  buf[26] = (uint8_t)((pkt_hdr >> 16) & 0xffU);
  buf[27] = (uint8_t)((pkt_hdr >> 24) & 0xffU);

  /* rx_hdr at end: hdr_offset=24, pkt_count=1 */
  rx_hdr = (24U << 16) | 1U;
  buf[28] = (uint8_t)(rx_hdr & 0xffU);
  buf[29] = (uint8_t)((rx_hdr >> 8) & 0xffU);
  buf[30] = (uint8_t)((rx_hdr >> 16) & 0xffU);
  buf[31] = (uint8_t)((rx_hdr >> 24) & 0xffU);

  TEST_ASSERT(usb_nic_ax88179_parse_rx_hdr(buf, 32, &off, &len));
  TEST_ASSERT_EQ_UINT(2, off);
  TEST_ASSERT_EQ_UINT(14, len);

  /* Bad pseudo header. */
  buf[0] = 0x00;
  TEST_ASSERT(!usb_nic_ax88179_parse_rx_hdr(buf, 32, &off, &len));
}
