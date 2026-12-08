/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include "usb_cdc.h"

#include <stddef.h>
#include <stdint.h>

static uint16_t read_le16(const uint8_t *p) {
  return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static uint32_t read_le32(const uint8_t *p) {
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
         ((uint32_t)p[3] << 24);
}

static void write_le16(uint8_t *p, uint16_t value) {
  p[0] = (uint8_t)(value & 0xffU);
  p[1] = (uint8_t)((value >> 8) & 0xffU);
}

static void write_le32(uint8_t *p, uint32_t value) {
  p[0] = (uint8_t)(value & 0xffU);
  p[1] = (uint8_t)((value >> 8) & 0xffU);
  p[2] = (uint8_t)((value >> 16) & 0xffU);
  p[3] = (uint8_t)((value >> 24) & 0xffU);
}

static bool is_hex(char c) {
  return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') ||
         (c >= 'A' && c <= 'F');
}

static uint8_t hex_value(char c) {
  if (c >= '0' && c <= '9')
    return (uint8_t)(c - '0');
  if (c >= 'a' && c <= 'f')
    return (uint8_t)(10 + c - 'a');
  return (uint8_t)(10 + c - 'A');
}

static uint16_t align_up_u16(uint16_t value, uint16_t alignment) {
  uint16_t rem;

  if (alignment <= 1)
    return value;
  rem = (uint16_t)(value % alignment);
  if (rem == 0)
    return value;
  return (uint16_t)(value + (alignment - rem));
}

bool usb_cdc_parse_mac_string(const uint8_t *desc, uint16_t len,
                              uint8_t mac[6]) {
  char chars[12];
  size_t count = 0;
  uint16_t offset;
  size_t i;

  if (desc == NULL || mac == NULL || len < 2)
    return false;
  if (desc[1] != 0x03)
    return false;

  for (offset = 2; offset + 1 < len && count < 12; offset += 2) {
    char c = (char)desc[offset];

    if (desc[offset + 1] != 0)
      return false;
    if (c == '\0')
      break;
    if (!is_hex(c))
      return false;
    chars[count++] = c;
  }

  if (count != 12)
    return false;

  for (i = 0; i < 6; i++) {
    mac[i] =
        (uint8_t)((hex_value(chars[i * 2]) << 4) | hex_value(chars[i * 2 + 1]));
  }
  return true;
}

static void reset_data_alt(struct usb_cdc_info *info) {
  info->data_alt_setting = 0;
  info->has_data_interface = false;
  info->bulk_in.address = 0;
  info->bulk_in.max_packet = 0;
  info->bulk_out.address = 0;
  info->bulk_out.max_packet = 0;
}

bool usb_cdc_parse_config(const uint8_t *buf, uint16_t len,
                          struct usb_cdc_info *info) {
  uint16_t offset = 0;
  uint8_t current_iface = 0xffU;
  uint8_t current_class = 0;
  uint8_t current_subclass = 0;
  uint8_t current_proto = 0;
  uint8_t current_alt = 0;
  bool have_comm = false;
  bool have_ncm_func = false;
  bool have_rndis = false;
  uint8_t comm_iface = 0;
  uint8_t data_iface = 0;
  uint8_t mac_index = 0;
  uint8_t data_alt = 0;
  struct usb_cdc_ep comm_intr = {0, 0, 0};
  struct usb_cdc_ep data_in = {0, 0, 0};
  struct usb_cdc_ep data_out = {0, 0, 0};
  bool has_data = false;
  bool has_intr = false;
  uint16_t max_segment = 1514;
  uint16_t ntb_in_max = USB_CDC_MAX_NTB;
  uint16_t ntb_out_max = USB_CDC_MAX_NTB;
  uint16_t ndp_out_div = 0;
  uint16_t ndp_out_rem = 0;
  uint16_t ndp_out_align = 4;
  uint16_t ntb_out_max_datagrams = 0;

  if (buf == NULL || info == NULL || len < 4)
    return false;

  /* config_value is at offset 5 in the config descriptor. */
  if (len >= 9 && buf[1] == 0x02)
    info->config_value = buf[5];
  else
    info->config_value = 1;

  while (offset + 2 <= len) {
    uint8_t dlen = buf[offset];
    uint8_t dtype = buf[offset + 1];

    if (dlen < 2 || (uint16_t)(offset + dlen) > len)
      break;

    if (dtype == 0x04 && dlen >= 9) {
      /* Interface descriptor. */
      current_iface = buf[offset + 2];
      current_alt = buf[offset + 3];
      current_class = buf[offset + 5];
      current_subclass = buf[offset + 6];
      current_proto = buf[offset + 7];

      if (current_class == USB_CDC_CLASS_COMM &&
          (current_subclass == USB_CDC_SUBCLASS_ECM ||
           current_subclass == USB_CDC_SUBCLASS_NCM)) {
        have_comm = true;
        comm_iface = current_iface;
        if (current_subclass == USB_CDC_SUBCLASS_NCM)
          have_ncm_func = have_ncm_func || false;
      } else if (current_class == USB_CDC_CLASS_COMM &&
                 current_subclass == USB_CDC_SUBCLASS_ACM &&
                 current_proto == USB_CDC_PROTO_RNDIS) {
        have_comm = true;
        have_rndis = true;
        comm_iface = current_iface;
      } else if (current_class == USB_CDC_CLASS_DATA && have_comm) {
        /*
         * CDC data interface: alt 0 usually has no endpoints, alt 1 has
         * bulk endpoints. RNDIS exposes bulk endpoints on alt 0.
         * Prefer the alt setting that exposes bulk EPs.
         */
        if (!has_data || (data_in.address == 0 && data_out.address == 0)) {
          data_iface = current_iface;
          data_alt = current_alt;
          if (current_alt == 0) {
            reset_data_alt(info);
            has_data = true;
          }
        }
        if (current_alt != 0) {
          data_iface = current_iface;
          data_alt = current_alt;
          has_data = true;
          data_in.address = 0;
          data_in.max_packet = 0;
          data_out.address = 0;
          data_out.max_packet = 0;
        }
      }
    } else if (dtype == USB_CDC_CS_INTERFACE && dlen >= 4 && have_comm &&
               current_iface == comm_iface) {
      uint8_t subtype = buf[offset + 2];

      if (subtype == USB_CDC_SUBTYPE_ETHERNET && dlen >= 7) {
        mac_index = buf[offset + 3];
        max_segment = read_le16(buf + offset + 5);
        if (max_segment == 0)
          max_segment = 1514;
      } else if (subtype == USB_CDC_SUBTYPE_NCM && dlen >= 6) {
        have_ncm_func = true;
        /* bcdNcmVersion at +3, bmNetworkCapabilities at +5. */
        if (dlen >= 13) {
          ntb_in_max = (uint16_t)read_le32(buf + offset + 6);
          ndp_out_div = read_le16(buf + offset + 10);
          ndp_out_rem = read_le16(buf + offset + 12);
          /* dwNtbOutMaxSize at +14 (not present in short form). */
        }
        if (dlen >= 28) {
          ntb_out_max = (uint16_t)read_le32(buf + offset + 14);
          ndp_out_align = read_le16(buf + offset + 18);
          ntb_out_max_datagrams = read_le16(buf + offset + 20);
        }
      }
    } else if (dtype == 0x05 && dlen >= 7) {
      /* Endpoint descriptor. */
      uint8_t addr = buf[offset + 2];
      uint8_t attr = buf[offset + 3];
      uint16_t mps = read_le16(buf + offset + 4);
      uint8_t ep_interval = buf[offset + 6];

      if (have_comm && current_iface == comm_iface && (attr & 0x3U) == 0x3U &&
          (addr & 0x80U) != 0) {
        comm_intr.address = addr;
        comm_intr.max_packet = mps;
        comm_intr.interval = ep_interval;
        has_intr = true;
      } else if (have_comm && current_iface == data_iface &&
                 (attr & 0x3U) == 0x2U) {
        /*
         * Accept bulk endpoints on the selected data alt setting. RNDIS
         * uses alt 0; CDC ECM/NCM usually use alt 1 but we also accept
         * alt 0 if it carries bulk endpoints.
         */
        if (current_alt == data_alt || !has_data) {
          if (current_alt != data_alt) {
            data_alt = current_alt;
            data_in.address = 0;
            data_in.max_packet = 0;
            data_out.address = 0;
            data_out.max_packet = 0;
          }
          if ((addr & 0x80U) != 0) {
            data_in.address = addr;
            data_in.max_packet = mps;
            data_in.interval = ep_interval;
          } else {
            data_out.address = addr;
            data_out.max_packet = mps;
            data_out.interval = ep_interval;
          }
          has_data = true;
        }
      }
    }

    offset = (uint16_t)(offset + dlen);
  }

  if (!have_comm)
    return false;
  if (data_in.address == 0 || data_out.address == 0)
    return false;

  if (have_ncm_func)
    info->kind = USB_CDC_KIND_NCM;
  else if (have_rndis)
    info->kind = USB_CDC_KIND_RNDIS;
  else
    info->kind = USB_CDC_KIND_ECM;

  info->comm_interface = comm_iface;
  info->data_interface = data_iface;
  info->has_data_interface = has_data;
  info->data_alt_setting = data_alt;
  info->mac_string_index = mac_index;
  info->bulk_in = data_in;
  info->bulk_out = data_out;
  info->intr_in = comm_intr;
  info->has_intr_in = has_intr;
  info->max_segment_size = max_segment;
  info->ntb_in_max_size = ntb_in_max == 0 ? USB_CDC_MAX_NTB : ntb_in_max;
  info->ntb_out_max_size = ntb_out_max == 0 ? USB_CDC_MAX_NTB : ntb_out_max;
  if (info->ntb_out_max_size > USB_CDC_MAX_NTB)
    info->ntb_out_max_size = USB_CDC_MAX_NTB;
  info->ndp_out_divisor = ndp_out_div;
  info->ndp_out_payload_remainder = ndp_out_rem;
  info->ndp_out_alignment = ndp_out_align == 0 ? 4 : ndp_out_align;
  info->ntb_out_max_datagrams = ntb_out_max_datagrams;

  return true;
}

uint16_t usb_cdc_ncm_build_ntb16(uint8_t *out, uint16_t out_size,
                                 uint16_t ndp_alignment, uint16_t ndp_divisor,
                                 uint16_t ndp_remainder,
                                 const uint8_t *const *frames,
                                 const uint16_t *lengths, uint16_t count,
                                 uint16_t next_sequence) {
  uint16_t ndp_offset;
  uint16_t ndp_len;
  uint16_t data_offset;
  uint16_t i;
  uint16_t total;

  if (out == NULL || frames == NULL || lengths == NULL || count == 0)
    return 0;
  if (out_size < USB_CDC_NTH16_LEN + USB_CDC_NDP16_HEADER_LEN + 4)
    return 0;

  ndp_offset = USB_CDC_NTH16_LEN;
  ndp_offset = align_up_u16(ndp_offset, ndp_alignment == 0 ? 4 : ndp_alignment);
  ndp_len = (uint16_t)(USB_CDC_NDP16_HEADER_LEN + (count + 1U) * 4U);
  data_offset = (uint16_t)(ndp_offset + ndp_len);

  /*
   * Place datagrams after NDP. Apply divisor/remainder constraint to the
   * first datagram start when requested.
   */
  if (ndp_divisor > 1) {
    uint16_t rem = (uint16_t)(data_offset % ndp_divisor);
    uint16_t want = (uint16_t)(ndp_remainder % ndp_divisor);

    if (rem != want) {
      uint16_t delta = (uint16_t)((want + ndp_divisor - rem) % ndp_divisor);
      data_offset = (uint16_t)(data_offset + delta);
    }
  }
  data_offset =
      align_up_u16(data_offset, ndp_alignment == 0 ? 4 : ndp_alignment);

  /* Compute total size. */
  total = data_offset;
  for (i = 0; i < count; i++) {
    uint16_t frame_len = lengths[i];

    if (frame_len == 0)
      return 0;
    if ((uint32_t)total + frame_len > out_size)
      return 0;
    total = (uint16_t)(total + frame_len);
    if (i + 1U < count) {
      total = align_up_u16(total, ndp_alignment == 0 ? 4 : ndp_alignment);
      if (ndp_divisor > 1) {
        uint16_t rem = (uint16_t)(total % ndp_divisor);
        uint16_t want = (uint16_t)(ndp_remainder % ndp_divisor);
        if (rem != want)
          total =
              (uint16_t)(total + ((want + ndp_divisor - rem) % ndp_divisor));
      }
    }
  }

  for (i = 0; i < total; i++)
    out[i] = 0;

  /* NTH16 */
  write_le32(out + 0, USB_CDC_NTH16_SIGNATURE);
  write_le16(out + 4, USB_CDC_NTH16_LEN);
  write_le16(out + 6, next_sequence);
  write_le16(out + 8, total);
  write_le16(out + 10, ndp_offset);

  /* NDP16 */
  write_le32(out + ndp_offset + 0, USB_CDC_NDP16_SIGNATURE);
  write_le16(out + ndp_offset + 4, ndp_len);
  write_le16(out + ndp_offset + 6, 0);

  /* Datagram entries */
  {
    uint16_t cursor = data_offset;

    for (i = 0; i < count; i++) {
      uint16_t frame_len = lengths[i];
      uint16_t entry =
          (uint16_t)(ndp_offset + USB_CDC_NDP16_HEADER_LEN + i * 4U);
      uint16_t j;

      write_le16(out + entry + 0, cursor);
      write_le16(out + entry + 2, frame_len);
      for (j = 0; j < frame_len; j++)
        out[cursor + j] = frames[i][j];
      cursor = (uint16_t)(cursor + frame_len);
      if (i + 1U < count) {
        cursor = align_up_u16(cursor, ndp_alignment == 0 ? 4 : ndp_alignment);
        if (ndp_divisor > 1) {
          uint16_t rem = (uint16_t)(cursor % ndp_divisor);
          uint16_t want = (uint16_t)(ndp_remainder % ndp_divisor);
          if (rem != want)
            cursor =
                (uint16_t)(cursor + ((want + ndp_divisor - rem) % ndp_divisor));
        }
      }
    }
    /* terminating entry already zeroed */
    (void)cursor;
  }

  return total;
}

uint16_t usb_cdc_ncm_parse_ntb16(const uint8_t *ntb, uint16_t len,
                                 uint16_t *out_offsets, uint16_t *out_lengths,
                                 uint16_t max_datagrams) {
  uint16_t ndp_index;
  uint16_t block_len;
  uint16_t ndp_len;
  uint16_t count = 0;
  uint16_t entry_offset;

  if (ntb == NULL || out_offsets == NULL || out_lengths == NULL ||
      max_datagrams == 0)
    return 0;
  if (len < USB_CDC_NTH16_LEN)
    return 0;
  if (read_le32(ntb + 0) != USB_CDC_NTH16_SIGNATURE)
    return 0;
  if (read_le16(ntb + 4) < USB_CDC_NTH16_LEN)
    return 0;

  block_len = read_le16(ntb + 8);
  if (block_len == 0 || block_len > len)
    block_len = len;
  ndp_index = read_le16(ntb + 10);
  if (ndp_index < USB_CDC_NTH16_LEN ||
      (uint32_t)ndp_index + USB_CDC_NDP16_HEADER_LEN > block_len)
    return 0;
  if (read_le32(ntb + ndp_index) != USB_CDC_NDP16_SIGNATURE)
    return 0;

  ndp_len = read_le16(ntb + ndp_index + 4);
  if (ndp_len < USB_CDC_NDP16_HEADER_LEN ||
      (uint32_t)ndp_index + ndp_len > block_len)
    return 0;

  for (entry_offset = (uint16_t)(ndp_index + USB_CDC_NDP16_HEADER_LEN);
       (uint32_t)entry_offset + 4 <= (uint32_t)ndp_index + ndp_len &&
       count < max_datagrams;
       entry_offset = (uint16_t)(entry_offset + 4)) {
    uint16_t dg_index = read_le16(ntb + entry_offset);
    uint16_t dg_len = read_le16(ntb + entry_offset + 2);

    if (dg_index == 0 && dg_len == 0)
      break;
    if (dg_len == 0)
      continue;
    if ((uint32_t)dg_index + dg_len > block_len)
      continue;
    if (dg_index < USB_CDC_NTH16_LEN)
      continue;

    out_offsets[count] = dg_index;
    out_lengths[count] = dg_len;
    count++;
  }

  return count;
}
