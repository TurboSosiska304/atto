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

/* --- Stage 2: STA management --- */

#define NET80211_STA_IDLE 0U
#define NET80211_STA_SCANNING 1U
#define NET80211_STA_FOUND 2U
#define NET80211_STA_AUTHENTICATING 3U
#define NET80211_STA_AUTHENTICATED 4U
#define NET80211_STA_ASSOCIATING 5U
#define NET80211_STA_ASSOCIATED 6U
#define NET80211_STA_FAILED 7U

#define NET80211_SCAN_MAX_RESULTS 4U

#define NET80211_REASON_NONE 0
#define NET80211_REASON_TIMEOUT 1
#define NET80211_REASON_AUTH_REJECT 2
#define NET80211_REASON_ASSOC_REJECT 3
#define NET80211_REASON_BAD_FRAME 4
#define NET80211_REASON_NO_SELECTION 5
#define NET80211_REASON_DEAUTH 6
#define NET80211_REASON_DISASSOC 7
#define NET80211_REASON_BAD_RSN 8

#define NET80211_STA_EVENT_NONE 0U
#define NET80211_STA_EVENT_SCAN_RESULT 1U
#define NET80211_STA_EVENT_SCAN_DONE 2U
#define NET80211_STA_EVENT_AUTH_OK 3U
#define NET80211_STA_EVENT_ASSOC_OK 4U
#define NET80211_STA_EVENT_DEAUTH 5U
#define NET80211_STA_EVENT_DISASSOC 6U
#define NET80211_STA_EVENT_TIMEOUT 7U
#define NET80211_STA_EVENT_RETRY 8U

#define NET80211_FC_SUBTYPE_DEAUTH 0x00c0U
#define NET80211_FC_SUBTYPE_DISASSOC 0x00a0U
#define NET80211_FC_SUBTYPE_REASSOC_REQ 0x0020U
#define NET80211_FC_SUBTYPE_REASSOC_RESP 0x0030U

struct net80211_scan_result {
  uint8_t bssid[NET80211_ADDR_LEN];
  uint8_t ssid[32];
  uint8_t ssid_len;
  uint8_t channel;
  uint8_t has_rsn;
  int8_t rssi;
  uint16_t capability;
  uint8_t used;
  uint8_t _pad2[3];
};

struct net80211_sta {
  uint32_t state;
  int32_t reason;
  int16_t selected;
  uint8_t scan_count;
  uint8_t _pad;
  uint32_t timeout_ms;
  uint32_t elapsed_ms;
  uint8_t local[NET80211_ADDR_LEN];
  uint8_t bssid[NET80211_ADDR_LEN];
  uint8_t ssid[32];
  uint8_t ssid_len;
  uint8_t channel;
  uint8_t has_rsn;
  uint8_t _pad2;
  uint16_t capability;
  uint16_t listen_interval;
  uint16_t last_seq_ctrl;
  uint16_t _pad3;
  struct net80211_scan_result results[NET80211_SCAN_MAX_RESULTS];
  uint32_t event;
  uint8_t retry_count;
  uint8_t retry_limit;
  uint16_t dwell_ms;
  int8_t last_rssi;
  uint8_t _pad4[3];
};

struct net80211_auth_resp {
  uint16_t algorithm;
  uint16_t seq_num;
  uint16_t status_code;
};

struct net80211_assoc_resp {
  uint16_t capability;
  uint16_t status_code;
  uint16_t aid;
};

int net80211_sta_init(struct net80211_sta *sta);
uint32_t net80211_sta_state(const struct net80211_sta *sta);
int32_t net80211_sta_reason(const struct net80211_sta *sta);
int net80211_sta_scan_start(struct net80211_sta *sta, uint32_t timeout_ms);
int net80211_sta_scan_feed(struct net80211_sta *sta, const uint8_t *frame,
                           size_t len);
uint8_t net80211_sta_scan_count(const struct net80211_sta *sta);
int net80211_sta_scan_result(const struct net80211_sta *sta, uint8_t index,
                             struct net80211_scan_result *out);
int net80211_sta_select(struct net80211_sta *sta, uint8_t index);
int net80211_sta_begin_auth(struct net80211_sta *sta, uint32_t timeout_ms);
int net80211_sta_begin_assoc(struct net80211_sta *sta, uint32_t timeout_ms,
                             uint16_t listen_interval);
int net80211_parse_auth_resp(const uint8_t *frame, size_t len,
                             struct net80211_auth_resp *out);
int net80211_parse_assoc_resp(const uint8_t *frame, size_t len,
                              struct net80211_assoc_resp *out);
int net80211_sta_feed_auth(struct net80211_sta *sta, const uint8_t *frame,
                           size_t len);
int net80211_sta_feed_assoc(struct net80211_sta *sta, const uint8_t *frame,
                            size_t len);
int net80211_sta_tick(struct net80211_sta *sta, uint32_t delta_ms);
int net80211_sta_scan_feed_rssi(struct net80211_sta *sta, const uint8_t *frame,
                                size_t len, int8_t rssi);
int net80211_sta_set_retry_limit(struct net80211_sta *sta, uint8_t limit);
uint32_t net80211_sta_event(const struct net80211_sta *sta);
int net80211_sta_clear_event(struct net80211_sta *sta);
int net80211_sta_set_local(struct net80211_sta *sta, const uint8_t *local);
int net80211_sta_set_ssid(struct net80211_sta *sta, const uint8_t *ssid,
                          size_t ssid_len);
int net80211_sta_scan_done(struct net80211_sta *sta);
int net80211_sta_build_probe_req(const struct net80211_sta *sta, uint8_t *buf,
                                 size_t cap, uint16_t seq_ctrl);
int net80211_sta_build_auth(const struct net80211_sta *sta, uint8_t *buf,
                            size_t cap, uint16_t seq_ctrl);
int net80211_sta_build_assoc(const struct net80211_sta *sta, uint8_t *buf,
                             size_t cap, uint16_t seq_ctrl,
                             const uint8_t *rsn, size_t rsn_len);
int net80211_build_reassoc_request(uint8_t *buf, size_t cap, const uint8_t *dst,
                                   const uint8_t *src, const uint8_t *bssid,
                                   uint16_t seq_ctrl, uint16_t capability,
                                   uint16_t listen_interval,
                                   const uint8_t *current_ap,
                                   const uint8_t *ssid, size_t ssid_len,
                                   const uint8_t *rates, size_t rates_len,
                                   const uint8_t *rsn, size_t rsn_len);
int net80211_sta_build_reassoc(const struct net80211_sta *sta, uint8_t *buf,
                               size_t cap, uint16_t seq_ctrl,
                               const uint8_t *current_ap, const uint8_t *rsn,
                               size_t rsn_len);
struct net80211_deauth_info {
  uint16_t reason_code;
};
int net80211_parse_deauth(const uint8_t *frame, size_t len,
                          struct net80211_deauth_info *out);
int net80211_sta_feed_deauth(struct net80211_sta *sta, const uint8_t *frame,
                             size_t len);
int net80211_sta_feed_disassoc(struct net80211_sta *sta, const uint8_t *frame,
                               size_t len);
int net80211_sta_feed_reassoc_resp(struct net80211_sta *sta,
                                   const uint8_t *frame, size_t len);
int net80211_validate_rsn_ie(const uint8_t *data, size_t len);
int net80211_validate_ht_ie(const uint8_t *data, size_t len);
int net80211_validate_qos_ie(uint8_t id, const uint8_t *data, size_t len);

/* --- Stage 2: EAPOL/WPA2 4-way handshake leaf --- */

#define NET80211_EAPOL_TYPE_KEY 3U
#define NET80211_EAPOL_DESC_RSN 2U

#define NET80211_KEY_INFO_ACK (1U << 7)
#define NET80211_KEY_INFO_MIC (1U << 8)
#define NET80211_KEY_INFO_SECURE (1U << 9)
#define NET80211_KEY_INFO_INSTALL (1U << 6)
#define NET80211_KEY_INFO_PAIRWISE (1U << 3)

#define NET80211_WPA_IDLE 0U
#define NET80211_WPA_WAIT_MSG1 1U
#define NET80211_WPA_WAIT_MSG3 2U
#define NET80211_WPA_COMPLETE 3U
#define NET80211_WPA_FAILED 4U

struct net80211_eapol_key_frame {
  uint8_t version;
  uint8_t packet_type;
  uint16_t body_len;
  uint8_t descriptor_type;
  uint16_t key_info;
  uint16_t key_length;
  uint8_t replay_counter[8];
  uint8_t key_nonce[32];
  uint8_t key_iv[16];
  uint8_t key_rsc[8];
  uint8_t key_id[8];
  uint8_t key_mic[16];
  uint16_t key_data_len;
};

struct net80211_wpa_state {
  uint32_t state;
  uint8_t replay_counter[8];
  uint8_t anonce[32];
  uint8_t snonce[32];
};

typedef int (*net80211_mic_verify_fn)(void *ctx,
                                      const uint8_t *frame_with_zeroed_mic,
                                      size_t frame_len, const uint8_t *mic);
typedef int (*net80211_key_install_fn)(void *ctx, const uint8_t *key_data,
                                       size_t key_data_len);

int net80211_eapol_parse(const uint8_t *frame, size_t len,
                         struct net80211_eapol_key_frame *out,
                         size_t *key_data_off);
int net80211_eapol_build(uint8_t *buf, size_t cap,
                         const struct net80211_eapol_key_frame *key,
                         const uint8_t *key_data, size_t key_data_len);

int net80211_wpa_init(struct net80211_wpa_state *state);
int net80211_wpa_start(struct net80211_wpa_state *state);
uint32_t net80211_wpa_state(const struct net80211_wpa_state *state);
int net80211_wpa_rx_msg1(struct net80211_wpa_state *state, const uint8_t *frame,
                         size_t len, uint8_t *anonce_out);
int net80211_wpa_set_snonce(struct net80211_wpa_state *state,
                            const uint8_t *snonce);
int net80211_wpa_rx_msg3(struct net80211_wpa_state *state, const uint8_t *frame,
                         size_t len, net80211_mic_verify_fn verify_mic,
                         net80211_key_install_fn install_keys, void *ctx,
                         uint8_t *scratch, size_t scratch_cap);
int net80211_wpa_build_msg2(const struct net80211_wpa_state *state,
                            uint8_t *buf, size_t cap, const uint8_t *snonce,
                            const uint8_t *mic, const uint8_t *rsn_ie,
                            size_t rsn_ie_len);
int net80211_wpa_build_msg4(const struct net80211_wpa_state *state,
                            uint8_t *buf, size_t cap, const uint8_t *mic);
int net80211_wpa_rx_group_msg1(struct net80211_wpa_state *state,
                               const uint8_t *frame, size_t len,
                               net80211_mic_verify_fn verify_mic,
                               net80211_key_install_fn install_gtk,
                               void *ctx, uint8_t *scratch,
                               size_t scratch_cap);
int net80211_wpa_build_group_msg2(const struct net80211_wpa_state *state,
                                  uint8_t *buf, size_t cap,
                                  const uint8_t *mic);

/* --- Stage 2: CCMP helpers --- */

#define NET80211_CCMP_HDR_LEN 8U
#define NET80211_CCMP_NONCE_LEN 13U
#define NET80211_CCMP_PN_LEN 6U
#define NET80211_CCMP_MIC_LEN 8U

struct net80211_ccmp_hdr {
  uint8_t pn[NET80211_CCMP_PN_LEN];
  uint8_t key_id;
};

typedef int (*net80211_ccm_crypt_fn)(void *ctx, const uint8_t *key,
                                     size_t key_len, const uint8_t *nonce,
                                     const uint8_t *aad, size_t aad_len,
                                     const uint8_t *input, size_t input_len,
                                     uint8_t *output, size_t output_cap,
                                     size_t *out_len, int encrypt);

int net80211_ccmp_build_header(uint8_t *buf, size_t cap,
                               const struct net80211_ccmp_hdr *hdr);
int net80211_ccmp_parse_header(const uint8_t *buf, size_t len,
                               struct net80211_ccmp_hdr *out);
int net80211_ccmp_build_nonce(uint8_t *out, size_t cap, uint8_t priority,
                              const uint8_t *addr2, const uint8_t *pn);
int net80211_ccmp_build_aad(uint8_t *out, size_t cap, uint16_t fc_masked,
                            const uint8_t *a1, const uint8_t *a2,
                            const uint8_t *a3, uint16_t sc_masked);
int net80211_ccmp_crypt(net80211_ccm_crypt_fn crypt, void *ctx,
                        const uint8_t *key, size_t key_len,
                        const uint8_t *nonce, const uint8_t *aad,
                        size_t aad_len, const uint8_t *input, size_t input_len,
                        uint8_t *output, size_t output_cap, size_t *out_len,
                        int encrypt);
