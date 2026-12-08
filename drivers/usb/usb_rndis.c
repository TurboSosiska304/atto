/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include "usb_rndis.h"

static uint32_t rd_le32(const uint8_t *p) {
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
         ((uint32_t)p[3] << 24);
}

static void wr_le32(uint8_t *p, uint32_t v) {
  p[0] = (uint8_t)(v & 0xffU);
  p[1] = (uint8_t)((v >> 8) & 0xffU);
  p[2] = (uint8_t)((v >> 16) & 0xffU);
  p[3] = (uint8_t)((v >> 24) & 0xffU);
}

static bool check_cmplt(const uint8_t *buf, uint32_t len, uint32_t type,
                        uint32_t request_id, uint32_t min_len) {
  uint32_t msg_len;
  uint32_t status;

  if (buf == NULL || len < min_len)
    return false;
  if (rd_le32(buf + 0) != type)
    return false;
  msg_len = rd_le32(buf + 4);
  if (msg_len < min_len || msg_len > len)
    return false;
  if (rd_le32(buf + 8) != request_id)
    return false;
  status = rd_le32(buf + 12);
  if (status != USB_RNDIS_STATUS_SUCCESS)
    return false;
  return true;
}

uint32_t usb_rndis_build_initialize(uint8_t *buf, uint32_t buf_len,
                                    uint32_t request_id,
                                    uint32_t max_transfer) {
  uint32_t len = 24;

  if (buf == NULL || buf_len < len)
    return 0;
  for (uint32_t i = 0; i < len; i++)
    buf[i] = 0;
  wr_le32(buf + 0, USB_RNDIS_MSG_INITIALIZE);
  wr_le32(buf + 4, len);
  wr_le32(buf + 8, request_id);
  wr_le32(buf + 12, 1); /* major */
  wr_le32(buf + 16, 0); /* minor */
  wr_le32(buf + 20, max_transfer);
  return len;
}

bool usb_rndis_parse_initialize_cmplt(const uint8_t *buf, uint32_t len,
                                      uint32_t request_id,
                                      uint32_t *max_transfer) {
  uint32_t max_xfer;

  if (!check_cmplt(buf, len, USB_RNDIS_MSG_INITIALIZE_CMPLT, request_id, 52))
    return false;
  /* major/minor */
  if (rd_le32(buf + 16) != 1)
    return false;
  max_xfer = rd_le32(buf + 28);
  if (max_transfer != NULL && max_xfer != 0)
    *max_transfer = max_xfer;
  return true;
}

uint32_t usb_rndis_build_query(uint8_t *buf, uint32_t buf_len,
                               uint32_t request_id, uint32_t oid,
                               const void *data, uint32_t data_len) {
  /*
   * QUERY_MSG: type,len,reqid,oid,info_len,info_offset( from reqid=8
   * ),device_vc_handle header 28 bytes.
   */
  uint32_t total = 28 + data_len;

  if (buf == NULL || buf_len < total)
    return 0;
  if (data_len > 0 && data == NULL)
    return 0;
  for (uint32_t i = 0; i < total; i++)
    buf[i] = 0;
  wr_le32(buf + 0, USB_RNDIS_MSG_QUERY);
  wr_le32(buf + 4, total);
  wr_le32(buf + 8, request_id);
  wr_le32(buf + 12, oid);
  wr_le32(buf + 16, data_len);
  wr_le32(buf + 20, data_len == 0 ? 0 : 20); /* 20 bytes after RequestId */
  wr_le32(buf + 24, 0);                      /* device_vc_handle */
  if (data_len > 0) {
    const uint8_t *src = (const uint8_t *)data;
    for (uint32_t i = 0; i < data_len; i++)
      buf[28 + i] = src[i];
  }
  return total;
}

bool usb_rndis_parse_query_cmplt(const uint8_t *buf, uint32_t len,
                                 uint32_t request_id, void *out,
                                 uint32_t out_len, uint32_t *out_len_actual) {
  uint32_t msg_len;
  uint32_t info_len;
  uint32_t info_off;
  uint32_t start;
  uint8_t *dst = (uint8_t *)out;

  if (out_len_actual != NULL)
    *out_len_actual = 0;
  if (!check_cmplt(buf, len, USB_RNDIS_MSG_QUERY_CMPLT, request_id, 24))
    return false;
  msg_len = rd_le32(buf + 4);
  info_len = rd_le32(buf + 16);
  info_off = rd_le32(buf + 20);
  /* info_off is from start of RequestId field (offset 8). */
  start = 8 + info_off;
  if (info_len > 0) {
    if ((uint64_t)start + info_len > msg_len)
      return false;
    if ((uint64_t)start + info_len > len)
      return false;
  }
  if (out_len_actual != NULL)
    *out_len_actual = info_len;
  if (dst != NULL) {
    if (out_len < info_len)
      return false;
    for (uint32_t i = 0; i < info_len; i++)
      dst[i] = buf[start + i];
  }
  return true;
}

uint32_t usb_rndis_build_set(uint8_t *buf, uint32_t buf_len,
                             uint32_t request_id, uint32_t oid,
                             const void *data, uint32_t data_len) {
  uint32_t total = 28 + data_len;

  if (buf == NULL || buf_len < total)
    return 0;
  if (data_len > 0 && data == NULL)
    return 0;
  for (uint32_t i = 0; i < total; i++)
    buf[i] = 0;
  wr_le32(buf + 0, USB_RNDIS_MSG_SET);
  wr_le32(buf + 4, total);
  wr_le32(buf + 8, request_id);
  wr_le32(buf + 12, oid);
  wr_le32(buf + 16, data_len);
  wr_le32(buf + 20, data_len == 0 ? 0 : 20);
  wr_le32(buf + 24, 0); /* device_vc_handle */
  if (data_len > 0) {
    const uint8_t *src = (const uint8_t *)data;
    for (uint32_t i = 0; i < data_len; i++)
      buf[28 + i] = src[i];
  }
  return total;
}

bool usb_rndis_parse_set_cmplt(const uint8_t *buf, uint32_t len,
                               uint32_t request_id) {
  return check_cmplt(buf, len, USB_RNDIS_MSG_SET_CMPLT, request_id, 16);
}

uint32_t usb_rndis_build_keepalive(uint8_t *buf, uint32_t buf_len,
                                   uint32_t request_id) {
  uint32_t len = 16;

  if (buf == NULL || buf_len < len)
    return 0;
  for (uint32_t i = 0; i < len; i++)
    buf[i] = 0;
  wr_le32(buf + 0, USB_RNDIS_MSG_KEEPALIVE);
  wr_le32(buf + 4, len);
  wr_le32(buf + 8, request_id);
  return len;
}

bool usb_rndis_parse_keepalive_cmplt(const uint8_t *buf, uint32_t len,
                                     uint32_t request_id) {
  return check_cmplt(buf, len, USB_RNDIS_MSG_KEEPALIVE_CMPLT, request_id, 16);
}

uint32_t usb_rndis_build_packet(uint8_t *buf, uint32_t buf_len,
                                const uint8_t *frame, uint32_t frame_len) {
  uint32_t header = 44;
  uint32_t total = header + frame_len;
  uint32_t i;

  if (buf == NULL || frame == NULL || frame_len == 0)
    return 0;
  if (buf_len < total)
    return 0;
  for (i = 0; i < header; i++)
    buf[i] = 0;
  wr_le32(buf + 0, USB_RNDIS_MSG_PACKET);
  wr_le32(buf + 4, total);
  /* DataOffset is relative to start of DataOffset field at byte 8. */
  wr_le32(buf + 8, header - 8);
  wr_le32(buf + 12, frame_len);
  wr_le32(buf + 16, 0); /* OOBDataOffset */
  wr_le32(buf + 20, 0); /* OOBDataLength */
  wr_le32(buf + 24, 0); /* NumOOBDataElements */
  wr_le32(buf + 28, 0); /* PerPacketInfoOffset */
  wr_le32(buf + 32, 0); /* PerPacketInfoLength */
  wr_le32(buf + 36, 0); /* VcHandle */
  wr_le32(buf + 40, 0); /* Reserved */
  for (i = 0; i < frame_len; i++)
    buf[header + i] = frame[i];
  return total;
}

bool usb_rndis_parse_packet(const uint8_t *buf, uint32_t len,
                            const uint8_t **frame, uint32_t *frame_len) {
  uint32_t msg_type;
  uint32_t msg_len;
  uint32_t data_off;
  uint32_t data_len;
  uint32_t start;

  if (frame != NULL)
    *frame = NULL;
  if (frame_len != NULL)
    *frame_len = 0;
  if (buf == NULL || len < 44)
    return false;

  msg_type = rd_le32(buf + 0);
  msg_len = rd_le32(buf + 4);
  data_off = rd_le32(buf + 8);
  data_len = rd_le32(buf + 12);

  if (msg_type != USB_RNDIS_MSG_PACKET)
    return false;
  if (msg_len < 44 || msg_len > len)
    return false;
  if (data_len == 0)
    return false;
  /* data_off relative to byte 8 */
  start = 8 + data_off;
  if (start < 44)
    return false;
  if ((uint64_t)start + data_len > msg_len)
    return false;
  if ((uint64_t)start + data_len > len)
    return false;

  if (frame != NULL)
    *frame = buf + start;
  if (frame_len != NULL)
    *frame_len = data_len;
  return true;
}
