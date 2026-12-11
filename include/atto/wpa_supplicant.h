/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#pragma once

#include <stddef.h>
#include <stdint.h>

#define WPA_PMK_LEN 32U
#define WPA_PTK_LEN 64U
#define WPA_KCK_LEN 16U
#define WPA_KEK_LEN 16U
#define WPA_TK_LEN 16U
#define WPA_NONCE_LEN 32U
#define WPA_MIC_LEN 16U

struct wpa_ptk {
  uint8_t kck[WPA_KCK_LEN];
  uint8_t kek[WPA_KEK_LEN];
  uint8_t tk[WPA_TK_LEN];
  uint8_t _reserved[16];
};

struct wpa_supplicant {
  uint8_t pmk[WPA_PMK_LEN];
  struct wpa_ptk ptk;
  uint8_t gtk[32];
  uint8_t gtk_len;
  uint8_t gtk_key_id;
  uint8_t ptk_valid;
  uint8_t gtk_valid;
  uint8_t anonce[WPA_NONCE_LEN];
  uint8_t snonce[WPA_NONCE_LEN];
  uint8_t aa[6];
  uint8_t spa[6];
};

int wpa_derive_pmk(const char *passphrase, const uint8_t *ssid, size_t ssid_len,
                   uint8_t out_pmk[WPA_PMK_LEN]);

int wpa_derive_ptk(const uint8_t pmk[WPA_PMK_LEN], const uint8_t aa[6],
                   const uint8_t spa[6], const uint8_t anonce[WPA_NONCE_LEN],
                   const uint8_t snonce[WPA_NONCE_LEN], struct wpa_ptk *out);

/* WPA2 EAPOL-Key MIC: HMAC-SHA1-128 over EAPOL frame (MIC field zeroed). */
int wpa_eapol_mic(const uint8_t kck[WPA_KCK_LEN], const uint8_t *eapol_frame,
                  size_t frame_len, uint8_t mic_out[WPA_MIC_LEN]);

/* Callback for Rust: verify MIC. ctx is struct wpa_supplicant*. */
int wpa_verify_mic_cb(void *ctx, const uint8_t *frame_with_zeroed_mic,
                      size_t frame_len, const uint8_t *mic);

/* Callback for Rust: install keys from msg3 key data. */
int wpa_install_keys_cb(void *ctx, const uint8_t *key_data,
                        size_t key_data_len);

/* Build minimal RSN IE for WPA2-PSK CCMP. Returns length or negative error. */
int wpa_build_rsn_ie(uint8_t *buf, size_t cap);

/* Validate RSN IE is WPA2-PSK CCMP (policy check, wraps Rust structural check).
 */
int wpa_validate_rsn_ie(const uint8_t *data, size_t len);

void wpa_supplicant_init(struct wpa_supplicant *wpa);
int wpa_supplicant_set_network(struct wpa_supplicant *wpa,
                               const char *passphrase, const uint8_t *ssid,
                               size_t ssid_len, const uint8_t aa[6],
                               const uint8_t spa[6]);
int wpa_supplicant_start_handshake(struct wpa_supplicant *wpa,
                                   const uint8_t anonce[WPA_NONCE_LEN]);

/* Parse/decrypt GTK from EAPOL key data (AES key unwrap). */
int wpa_unwrap_gtk(const uint8_t kek[WPA_KEK_LEN], const uint8_t *key_data,
                   size_t key_data_len, uint8_t *gtk_out, size_t *gtk_len_out,
                   uint8_t *key_id_out);
