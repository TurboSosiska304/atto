/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

static inline bool usb_nic_frame_len_valid(size_t len) {
  return len >= 14 && len <= 1518;
}

static inline bool usb_nic_parse_bulk_ep_desc(const uint8_t *desc, size_t dlen,
                                              uint8_t *addr, uint16_t *mps) {
  if (desc == NULL || addr == NULL || mps == NULL || dlen < 7)
    return false;
  if (desc[1] != 0x05)
    return false;
  if ((desc[3] & 0x3U) != 0x2U)
    return false;
  *addr = desc[2];
  *mps = (uint16_t)desc[4] | ((uint16_t)desc[5] << 8);
  return *mps != 0;
}

static inline bool usb_nic_ax88179_parse_rx_hdr(const uint8_t *buf, size_t len,
                                                size_t *frame_off,
                                                size_t *frame_len) {
  uint32_t rx_hdr;
  uint16_t hdr_offset;
  uint16_t pkt_count;
  uint32_t pkt_hdr;
  size_t pkt_len;
  size_t padlen = 2 + 4;

  if (buf == NULL || frame_off == NULL || frame_len == NULL || len < 4)
    return false;
  rx_hdr = (uint32_t)buf[len - 4] | ((uint32_t)buf[len - 3] << 8) |
           ((uint32_t)buf[len - 2] << 16) | ((uint32_t)buf[len - 1] << 24);
  hdr_offset = (uint16_t)(rx_hdr >> 16);
  pkt_count = (uint16_t)(rx_hdr & 0xffffU);
  if (pkt_count == 0 || hdr_offset >= len)
    return false;
  if ((size_t)hdr_offset + 4 > len - 4)
    return false;
  pkt_hdr = (uint32_t)buf[hdr_offset] | ((uint32_t)buf[hdr_offset + 1] << 8) |
            ((uint32_t)buf[hdr_offset + 2] << 16) |
            ((uint32_t)buf[hdr_offset + 3] << 24);
  pkt_len = (pkt_hdr >> 16) & 0x1fffU;
  if (pkt_len < 2 + 14 || pkt_len > len)
    return false;
  if (buf[0] != 0xee || buf[1] != 0xee)
    return false;
  if (pkt_len <= padlen)
    return false;
  *frame_off = 2;
  *frame_len = pkt_len - padlen;
  return usb_nic_frame_len_valid(*frame_len);
}
