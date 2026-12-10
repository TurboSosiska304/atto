/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#pragma once

#include <stddef.h>
#include <stdint.h>

#define NET80211_RUST_VERSION 1U

#define NET80211_OK 0
#define NET80211_ERR_INVAL (-1)
#define NET80211_ERR_TRUNC (-2)
#define NET80211_ERR_RANGE (-3)
#define NET80211_ERR_STATE (-4)

#define NET80211_HDR_LEN 24U
#define NET80211_ADDR_LEN 6U

#define NET80211_FC_TYPE_MGMT 0x0000U
#define NET80211_FC_SUBTYPE_BEACON 0x0080U
#define NET80211_FC_SUBTYPE_PROBE_REQ 0x0040U
#define NET80211_FC_SUBTYPE_PROBE_RESP 0x0050U
#define NET80211_FC_SUBTYPE_AUTH 0x00b0U
#define NET80211_FC_SUBTYPE_ASSOC_REQ 0x0000U
#define NET80211_FC_SUBTYPE_ASSOC_RESP 0x0010U

#define NET80211_IE_SSID 0U
#define NET80211_IE_RATES 1U
#define NET80211_IE_DS_PARAM 3U
#define NET80211_IE_RSN 48U

#define NET80211_SCAN_IDLE 0U
#define NET80211_SCAN_SCANNING 1U
#define NET80211_SCAN_FOUND 2U

struct net80211_hdr {
  uint16_t frame_control;
  uint16_t duration;
  uint8_t addr1[NET80211_ADDR_LEN];
  uint8_t addr2[NET80211_ADDR_LEN];
  uint8_t addr3[NET80211_ADDR_LEN];
  uint16_t seq_ctrl;
};

struct net80211_ie {
  uint8_t id;
  uint8_t len;
  uint16_t offset;
};

struct net80211_beacon_info {
  uint8_t timestamp[8];
  uint16_t beacon_interval;
  uint16_t capability;
  uint16_t ssid_offset;
  uint8_t ssid_len;
  uint8_t has_ssid;
  uint8_t has_rates;
  uint8_t has_ds;
  uint8_t has_rsn;
  uint8_t ds_channel;
  uint16_t rates_offset;
  uint8_t rates_len;
};

struct net80211_scan_state {
  uint32_t state;
  uint16_t last_frame_control;
  uint16_t last_seq_ctrl;
  uint8_t ssid_len;
  uint8_t ssid[32];
  uint8_t bssid[NET80211_ADDR_LEN];
  uint8_t channel;
  uint8_t has_rsn;
};

uint32_t net80211_rust_version(void);

void net80211_rust_log_version(void);

int net80211_parse_header(const uint8_t *frame, size_t len,
                          struct net80211_hdr *out);
int net80211_build_header(uint8_t *buf, size_t cap,
                          const struct net80211_hdr *hdr);

/*
 * Iterate information elements. Returns 1 when an IE is produced, 0 at end,
 * or a negative NET80211_ERR_* code on malformed input.
 */
int net80211_ie_next(const uint8_t *ies, size_t ies_len, size_t *offset,
                     uint8_t *out_id, uint8_t *out_len, size_t *out_data_off);

int net80211_parse_beacon(const uint8_t *frame, size_t len,
                          struct net80211_beacon_info *out);

int net80211_build_probe_request(uint8_t *buf, size_t cap, const uint8_t *dst,
                                 const uint8_t *src, const uint8_t *bssid,
                                 uint16_t seq_ctrl, const uint8_t *ssid,
                                 size_t ssid_len, const uint8_t *rates,
                                 size_t rates_len);

int net80211_build_auth_request(uint8_t *buf, size_t cap, const uint8_t *dst,
                                const uint8_t *src, const uint8_t *bssid,
                                uint16_t seq_ctrl);

int net80211_build_assoc_request(uint8_t *buf, size_t cap, const uint8_t *dst,
                                 const uint8_t *src, const uint8_t *bssid,
                                 uint16_t seq_ctrl, uint16_t capability,
                                 uint16_t listen_interval, const uint8_t *ssid,
                                 size_t ssid_len, const uint8_t *rates,
                                 size_t rates_len, const uint8_t *rsn,
                                 size_t rsn_len);

int net80211_scan_init(struct net80211_scan_state *state);
int net80211_scan_start(struct net80211_scan_state *state);
uint32_t net80211_scan_state(const struct net80211_scan_state *state);
int net80211_scan_feed(struct net80211_scan_state *state, const uint8_t *frame,
                       size_t len);
