/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/string.h>
#include <atto/wifi_sim.h>

#include <stddef.h>
#include <stdint.h>

static void proto_wr_le16(uint8_t *p, uint16_t v) {
  p[0] = (uint8_t)(v & 0xffU);
  p[1] = (uint8_t)((v >> 8) & 0xffU);
}

static void proto_copy_mac(uint8_t dst[6], const uint8_t src[6]) {
  memcpy(dst, src, 6);
}

static int proto_build_mgmt_hdr(uint8_t *buf, size_t cap, uint16_t fc,
                                const uint8_t *dst, const uint8_t *src,
                                const uint8_t *bssid, uint16_t seq_ctrl) {
  if (buf == NULL || dst == NULL || src == NULL || bssid == NULL || cap < 24U) {
    return -1;
  }
  proto_wr_le16(buf + 0, fc);
  proto_wr_le16(buf + 2, 0);
  proto_copy_mac(buf + 4, dst);
  proto_copy_mac(buf + 10, src);
  proto_copy_mac(buf + 16, bssid);
  proto_wr_le16(buf + 22, seq_ctrl);
  return 24;
}

static int proto_put_ie(uint8_t *buf, size_t cap, size_t pos, uint8_t id,
                        const uint8_t *data, uint8_t len) {
  if (buf == NULL || pos + 2U + (size_t)len > cap) {
    return -1;
  }
  buf[pos++] = id;
  buf[pos++] = len;
  if (len > 0 && data != NULL) {
    memcpy(buf + pos, data, len);
  }
  return (int)(pos + len);
}

int wifi_sim_build_beacon(const struct wifi_sim_ap *ap, uint8_t *buf,
                          size_t cap, uint16_t seq_ctrl) {
  static const uint8_t rates[4] = {0x82, 0x84, 0x8b, 0x96};
  static const uint8_t rsn[20] = {
      0x01, 0x00,             /* version */
      0x00, 0x0f, 0xac, 0x04, /* group CCMP */
      0x01, 0x00,             /* pairwise count */
      0x00, 0x0f, 0xac, 0x04, /* pairwise CCMP */
      0x01, 0x00,             /* akm count */
      0x00, 0x0f, 0xac, 0x02, /* PSK */
      0x00, 0x00              /* caps */
  };
  uint8_t bcast[6] = {0xff, 0xff, 0xff, 0xff, 0xff, 0xff};
  int hdr;
  size_t pos;
  int next;
  uint8_t ds;

  if (ap == NULL || buf == NULL) {
    return -1;
  }
  hdr = proto_build_mgmt_hdr(buf, cap, 0x0080U, bcast, ap->bssid, ap->bssid,
                             seq_ctrl);
  if (hdr < 0) {
    return -1;
  }
  pos = (size_t)hdr;
  if (pos + 12U > cap) {
    return -1;
  }
  memset(buf + pos, 0, 8);
  pos += 8;
  proto_wr_le16(buf + pos, 100);
  pos += 2;
  proto_wr_le16(buf + pos, ap->has_rsn ? 0x0011U : 0x0001U);
  pos += 2;

  next = proto_put_ie(buf, cap, pos, 0U, (const uint8_t *)ap->ssid,
                      (uint8_t)strlen(ap->ssid));
  if (next < 0) {
    return -1;
  }
  pos = (size_t)next;
  next = proto_put_ie(buf, cap, pos, 1U, rates, (uint8_t)sizeof(rates));
  if (next < 0) {
    return -1;
  }
  pos = (size_t)next;
  ds = ap->channel;
  next = proto_put_ie(buf, cap, pos, 3U, &ds, 1U);
  if (next < 0) {
    return -1;
  }
  pos = (size_t)next;
  if (ap->has_rsn) {
    next = proto_put_ie(buf, cap, pos, 48U, rsn, (uint8_t)sizeof(rsn));
    if (next < 0) {
      return -1;
    }
    pos = (size_t)next;
  }
  return (int)pos;
}

int wifi_sim_build_probe_resp(const struct wifi_sim_ap *ap, const uint8_t *dst,
                              const uint8_t *src, uint8_t *buf, size_t cap,
                              uint16_t seq_ctrl) {
  static const uint8_t rates[4] = {0x82, 0x84, 0x8b, 0x96};
  int hdr;
  size_t pos;
  int next;
  uint8_t ds;

  if (ap == NULL || buf == NULL || dst == NULL || src == NULL) {
    return -1;
  }
  hdr = proto_build_mgmt_hdr(buf, cap, 0x0050U, dst, src, ap->bssid, seq_ctrl);
  if (hdr < 0) {
    return -1;
  }
  pos = (size_t)hdr;
  if (pos + 12U > cap) {
    return -1;
  }
  memset(buf + pos, 0, 8);
  pos += 8;
  proto_wr_le16(buf + pos, 100);
  pos += 2;
  proto_wr_le16(buf + pos, 0x0001U);
  pos += 2;
  next = proto_put_ie(buf, cap, pos, 0U, (const uint8_t *)ap->ssid,
                      (uint8_t)strlen(ap->ssid));
  if (next < 0) {
    return -1;
  }
  pos = (size_t)next;
  next = proto_put_ie(buf, cap, pos, 1U, rates, (uint8_t)sizeof(rates));
  if (next < 0) {
    return -1;
  }
  pos = (size_t)next;
  ds = ap->channel;
  next = proto_put_ie(buf, cap, pos, 3U, &ds, 1U);
  if (next < 0) {
    return -1;
  }
  pos = (size_t)next;
  return (int)pos;
}
