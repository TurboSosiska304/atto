/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/crypto.h>
#include <atto/string.h>
#include <atto/wpa_supplicant.h>

static int mem_lt(const uint8_t *a, const uint8_t *b, size_t len) {
  size_t i;

  for (i = 0; i < len; i++) {
    if (a[i] != b[i]) {
      return a[i] < b[i];
    }
  }
  return 0;
}

int wpa_derive_pmk(const char *passphrase, const uint8_t *ssid, size_t ssid_len,
                   uint8_t out_pmK[WPA_PMK_LEN]) {
  size_t pass_len = 0;

  if (passphrase == NULL || ssid == NULL || ssid_len == 0 || ssid_len > 32) {
    return -1;
  }
  while (passphrase[pass_len] != '\0') {
    pass_len++;
  }
  if (pass_len < 8 || pass_len > 63) {
    return -1;
  }
  return atto_pbkdf2_sha1(passphrase, pass_len, ssid, ssid_len, 4096, out_pmK,
                          WPA_PMK_LEN);
}

int wpa_derive_ptk(const uint8_t pmk[WPA_PMK_LEN], const uint8_t aa[6],
                   const uint8_t spa[6], const uint8_t anonce[WPA_NONCE_LEN],
                   const uint8_t snonce[WPA_NONCE_LEN], struct wpa_ptk *out) {
  uint8_t data[6 + 6 + WPA_NONCE_LEN + WPA_NONCE_LEN];
  uint8_t ptk[WPA_PTK_LEN];
  const uint8_t *min_mac;
  const uint8_t *max_mac;
  const uint8_t *min_nonce;
  const uint8_t *max_nonce;
  int rc;

  if (pmk == NULL || aa == NULL || spa == NULL || anonce == NULL ||
      snonce == NULL || out == NULL) {
    return -1;
  }

  if (mem_lt(aa, spa, 6)) {
    min_mac = aa;
    max_mac = spa;
  } else {
    min_mac = spa;
    max_mac = aa;
  }
  if (mem_lt(anonce, snonce, WPA_NONCE_LEN)) {
    min_nonce = anonce;
    max_nonce = snonce;
  } else {
    min_nonce = snonce;
    max_nonce = anonce;
  }

  memcpy(data, min_mac, 6);
  memcpy(data + 6, max_mac, 6);
  memcpy(data + 12, min_nonce, WPA_NONCE_LEN);
  memcpy(data + 12 + WPA_NONCE_LEN, max_nonce, WPA_NONCE_LEN);

  rc = atto_prf_sha1(pmk, WPA_PMK_LEN, "Pairwise key expansion", data,
                     sizeof(data), ptk, sizeof(ptk));
  if (rc != 0) {
    return rc;
  }

  memcpy(out->kck, ptk, WPA_KCK_LEN);
  memcpy(out->kek, ptk + WPA_KCK_LEN, WPA_KEK_LEN);
  memcpy(out->tk, ptk + WPA_KCK_LEN + WPA_KEK_LEN, WPA_TK_LEN);
  memcpy(out->_reserved, ptk + WPA_KCK_LEN + WPA_KEK_LEN + WPA_TK_LEN, 16);
  memset(ptk, 0, sizeof(ptk));
  return 0;
}

int wpa_eapol_mic(const uint8_t kck[WPA_KCK_LEN], const uint8_t *eapol_frame,
                  size_t frame_len, uint8_t mic_out[WPA_MIC_LEN]) {
  uint8_t mac[ATTO_SHA1_DIGEST_LEN];

  if (kck == NULL || eapol_frame == NULL || mic_out == NULL) {
    return -1;
  }
  atto_hmac_sha1(kck, WPA_KCK_LEN, eapol_frame, frame_len, mac);
  memcpy(mic_out, mac, WPA_MIC_LEN);
  memset(mac, 0, sizeof(mac));
  return 0;
}

int wpa_verify_mic_cb(void *ctx, const uint8_t *frame_with_zeroed_mic,
                      size_t frame_len, const uint8_t *mic) {
  struct wpa_supplicant *wpa = (struct wpa_supplicant *)ctx;
  uint8_t expect[WPA_MIC_LEN];
  uint8_t diff = 0;
  size_t i;

  if (wpa == NULL || frame_with_zeroed_mic == NULL || mic == NULL) {
    return -1;
  }
  if (wpa->ptk_valid == 0) {
    return -1;
  }
  if (wpa_eapol_mic(wpa->ptk.kck, frame_with_zeroed_mic, frame_len, expect) !=
      0) {
    return -1;
  }
  for (i = 0; i < WPA_MIC_LEN; i++) {
    diff |= (uint8_t)(expect[i] ^ mic[i]);
  }
  memset(expect, 0, sizeof(expect));
  return diff == 0 ? 0 : -1;
}

int wpa_unwrap_gtk(const uint8_t kek[WPA_KEK_LEN], const uint8_t *key_data,
                   size_t key_data_len, uint8_t *gtk_out, size_t *gtk_len_out,
                   uint8_t *key_id_out) {
  uint8_t plain[64];
  size_t plain_len;
  size_t pos;

  if (kek == NULL || key_data == NULL || gtk_out == NULL ||
      gtk_len_out == NULL) {
    return -1;
  }
  if (key_data_len < 8 || key_data_len > sizeof(plain) + 8) {
    return -1;
  }

  /* WPA2: key data is encrypted with AES Key Wrap when key info says so. */
  plain_len = key_data_len - 8;
  if (atto_aes_unwrap(kek, WPA_KEK_LEN, key_data, key_data_len, plain) != 0) {
    return -1;
  }

  /* Walk KDEs to find GTK KDE (dd len 00 0f ac 01 keyinfo gtk...) */
  pos = 0;
  while (pos + 2 <= plain_len) {
    uint8_t id = plain[pos];
    uint8_t len = plain[pos + 1];

    if (pos + 2u + len > plain_len) {
      break;
    }
    if (id == 0xddu && len >= 6 && plain[pos + 2] == 0x00 &&
        plain[pos + 3] == 0x0f && plain[pos + 4] == 0xac &&
        plain[pos + 5] == 0x01) {
      size_t gtk_len = (size_t)len - 6;
      uint8_t keyinfo = plain[pos + 6];

      if (gtk_len == 0 || gtk_len > 32) {
        return -1;
      }
      memcpy(gtk_out, plain + pos + 8, gtk_len);
      *gtk_len_out = gtk_len;
      if (key_id_out != NULL) {
        *key_id_out = (uint8_t)(keyinfo & 0x03u);
      }
      memset(plain, 0, sizeof(plain));
      return 0;
    }
    pos += 2u + len;
  }

  memset(plain, 0, sizeof(plain));
  return -1;
}

int wpa_install_keys_cb(void *ctx, const uint8_t *key_data,
                        size_t key_data_len) {
  struct wpa_supplicant *wpa = (struct wpa_supplicant *)ctx;
  uint8_t gtk[32];
  size_t gtk_len = 0;
  uint8_t key_id = 0;
  int rc;

  if (wpa == NULL) {
    return -1;
  }
  if (wpa->ptk_valid == 0) {
    return -1;
  }

  rc = wpa_unwrap_gtk(wpa->ptk.kek, key_data, key_data_len, gtk, &gtk_len,
                      &key_id);
  if (rc != 0) {
    return rc;
  }

  memcpy(wpa->gtk, gtk, gtk_len);
  wpa->gtk_len = (uint8_t)gtk_len;
  wpa->gtk_key_id = key_id;
  wpa->gtk_valid = 1;
  memset(gtk, 0, sizeof(gtk));
  return 0;
}

int wpa_build_rsn_ie(uint8_t *buf, size_t cap) {
  static const uint8_t rsn[20] = {
      0x01u, 0x00u,               /* version 1 */
      0x00u, 0x0fu, 0xacu, 0x04u, /* group cipher: CCMP */
      0x01u, 0x00u,               /* pairwise count */
      0x00u, 0x0fu, 0xacu, 0x04u, /* pairwise: CCMP */
      0x01u, 0x00u,               /* akm count */
      0x00u, 0x0fu, 0xacu, 0x02u, /* akm: PSK */
      0x00u, 0x00u                /* capabilities */
  };

  if (buf == NULL || cap < sizeof(rsn)) {
    return -1;
  }
  memcpy(buf, rsn, sizeof(rsn));
  return (int)sizeof(rsn);
}

int wpa_validate_rsn_ie(const uint8_t *data, size_t len) {
  const uint8_t *buf = (const uint8_t *)data;
  uint16_t ver;
  uint16_t pc_count;
  uint16_t akm_count;
  size_t pos;
  size_t i;
  int has_ccmp = 0;
  int has_psk = 0;

  if (buf == NULL || len < 8) {
    return -1;
  }
  ver = (uint16_t)(buf[0] | ((uint16_t)buf[1] << 8));
  if (ver != 1) {
    return -1;
  }
  pc_count = (uint16_t)(buf[6] | ((uint16_t)buf[7] << 8));
  if (pc_count == 0 || pc_count > 4) {
    return -1;
  }
  pos = 8;
  if (pos + (size_t)pc_count * 4 + 2 > len) {
    return -1;
  }
  for (i = 0; i < pc_count; i++) {
    size_t off = pos + i * 4;

    if (buf[off] == 0x00 && buf[off + 1] == 0x0f && buf[off + 2] == 0xac &&
        buf[off + 3] == 4) {
      has_ccmp = 1;
    }
  }
  pos += (size_t)pc_count * 4;
  akm_count = (uint16_t)(buf[pos] | ((uint16_t)buf[pos + 1] << 8));
  pos += 2;
  if (akm_count == 0 || akm_count > 4 || pos + (size_t)akm_count * 4 > len) {
    return -1;
  }
  for (i = 0; i < akm_count; i++) {
    size_t off = pos + i * 4;

    if (buf[off] == 0x00 && buf[off + 1] == 0x0f && buf[off + 2] == 0xac &&
        buf[off + 3] == 2) {
      has_psk = 1;
    }
  }
  return (has_ccmp != 0 && has_psk != 0) ? 0 : -1;
}

void wpa_supplicant_init(struct wpa_supplicant *wpa) {
  if (wpa == NULL) {
    return;
  }
  memset(wpa, 0, sizeof(*wpa));
}

int wpa_supplicant_set_network(struct wpa_supplicant *wpa,
                               const char *passphrase, const uint8_t *ssid,
                               size_t ssid_len, const uint8_t aa[6],
                               const uint8_t spa[6]) {
  if (wpa == NULL || passphrase == NULL || ssid == NULL || aa == NULL ||
      spa == NULL) {
    return -1;
  }
  if (wpa_derive_pmk(passphrase, ssid, ssid_len, wpa->pmk) != 0) {
    return -1;
  }
  memcpy(wpa->aa, aa, 6);
  memcpy(wpa->spa, spa, 6);
  return 0;
}

static void fill_random_bytes(uint8_t *buf, size_t len) {
  /*
   * Deterministic filler for tests/freestanding bring-up. A real driver or
   * platform entropy source should replace this.
   */
  uint32_t x = 0x6d2b79f5u;
  size_t i;

  for (i = 0; i < len; i++) {
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    buf[i] = (uint8_t)(x & 0xffu);
    x += (uint32_t)i * 2654435761u;
  }
}

int wpa_supplicant_start_handshake(struct wpa_supplicant *wpa,
                                   const uint8_t anonce[WPA_NONCE_LEN]) {
  if (wpa == NULL || anonce == NULL) {
    return -1;
  }
  memcpy(wpa->anonce, anonce, WPA_NONCE_LEN);
  fill_random_bytes(wpa->snonce, WPA_NONCE_LEN);
  if (wpa_derive_ptk(wpa->pmk, wpa->aa, wpa->spa, wpa->anonce, wpa->snonce,
                     &wpa->ptk) != 0) {
    return -1;
  }
  wpa->ptk_valid = 1;
  return 0;
}
