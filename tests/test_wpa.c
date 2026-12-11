/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/crypto.h>
#include <atto/string.h>
#include <atto/wpa_supplicant.h>

#include "test.h"

static void test_wpa_pmk_derivation(void) {
  /* RFC 6070-like sanity: PBKDF2-SHA1 known vector already tested.
   * Here verify PMK derivation is deterministic and 32 bytes. */
  uint8_t pmk1[WPA_PMK_LEN];
  uint8_t pmk2[WPA_PMK_LEN];
  const uint8_t ssid[] = {'t', 'e', 's', 't'};

  TEST_ASSERT_EQ_INT(0,
                     wpa_derive_pmk("password123", ssid, sizeof(ssid), pmk1));
  TEST_ASSERT_EQ_INT(0,
                     wpa_derive_pmk("password123", ssid, sizeof(ssid), pmk2));
  TEST_ASSERT(memcmp(pmk1, pmk2, WPA_PMK_LEN) == 0);
  TEST_ASSERT_EQ_INT(-1, wpa_derive_pmk("short", ssid, sizeof(ssid), pmk1));
}

static void test_wpa_ptk_derivation_and_mic(void) {
  uint8_t pmk[WPA_PMK_LEN];
  struct wpa_ptk ptk;
  struct wpa_ptk ptk2;
  const uint8_t ssid[] = {'n', 'e', 't'};
  const uint8_t aa[6] = {0x00, 0x11, 0x22, 0x33, 0x44, 0x55};
  const uint8_t spa[6] = {0x66, 0x77, 0x88, 0x99, 0xaa, 0xbb};
  uint8_t anonce[WPA_NONCE_LEN];
  uint8_t snonce[WPA_NONCE_LEN];
  uint8_t frame[128];
  uint8_t mic[WPA_MIC_LEN];
  uint8_t mic2[WPA_MIC_LEN];

  memset(anonce, 0x11, sizeof(anonce));
  memset(snonce, 0x22, sizeof(snonce));
  TEST_ASSERT_EQ_INT(0, wpa_derive_pmk("passphrase", ssid, sizeof(ssid), pmk));
  TEST_ASSERT_EQ_INT(0, wpa_derive_ptk(pmk, aa, spa, anonce, snonce, &ptk));
  /* order independence for MAC/nonces */
  TEST_ASSERT_EQ_INT(0, wpa_derive_ptk(pmk, spa, aa, snonce, anonce, &ptk2));
  TEST_ASSERT(memcmp(&ptk, &ptk2, sizeof(ptk)) == 0);

  memset(frame, 0x5a, sizeof(frame));
  TEST_ASSERT_EQ_INT(0, wpa_eapol_mic(ptk.kck, frame, sizeof(frame), mic));
  TEST_ASSERT_EQ_INT(0, wpa_eapol_mic(ptk.kck, frame, sizeof(frame), mic2));
  TEST_ASSERT(memcmp(mic, mic2, WPA_MIC_LEN) == 0);
  frame[0] ^= 1;
  TEST_ASSERT_EQ_INT(0, wpa_eapol_mic(ptk.kck, frame, sizeof(frame), mic2));
  TEST_ASSERT(memcmp(mic, mic2, WPA_MIC_LEN) != 0);
}

static void test_wpa_rsn_ie_build_validate(void) {
  uint8_t ie[32];
  int len;

  len = wpa_build_rsn_ie(ie, sizeof(ie));
  TEST_ASSERT(len > 0);
  TEST_ASSERT_EQ_INT(0, wpa_validate_rsn_ie(ie, (size_t)len));
  ie[0] = 2; /* bad version */
  TEST_ASSERT_EQ_INT(-1, wpa_validate_rsn_ie(ie, (size_t)len));
}

static void test_wpa_gtk_unwrap(void) {
  /* Build a wrapped GTK KDE using AES key wrap and verify unwrap. */
  static const uint8_t kek[16] = {0, 1, 2,  3,  4,  5,  6,  7,
                                  8, 9, 10, 11, 12, 13, 14, 15};
  uint8_t plain[24];
  uint8_t wrapped[32];
  uint8_t gtk[32];
  size_t gtk_len = 0;
  uint8_t key_id = 0;
  struct atto_aes_ctx ctx;
  uint8_t a[8];
  uint8_t b[16];
  size_t n;
  size_t i;
  int j;
  uint64_t t;

  memset(plain, 0, sizeof(plain));
  /* GTK KDE: dd 16 00 0f ac 01 (keyinfo=0x00) 11 22 33 44 55 66 77 88 99 aa bb
   * cc dd ee ff 00 */
  plain[0] = 0xddu;
  plain[1] = 22;
  plain[2] = 0x00;
  plain[3] = 0x0f;
  plain[4] = 0xac;
  plain[5] = 0x01;
  plain[6] = 0x01; /* key id 1, tx */
  plain[7] = 0x00;
  {
    static const uint8_t gtk_val[16] = {1, 2,  3,  4,  5,  6,  7,  8,
                                        9, 10, 11, 12, 13, 14, 15, 16};
    memcpy(plain + 8, gtk_val, 16);
  }
  /* wrap 24 bytes (n=3 blocks) */
  n = 3;
  memset(a, 0xa6, 8);
  memcpy(wrapped + 8, plain, 24);
  TEST_ASSERT_EQ_INT(0, atto_aes_set_key(&ctx, kek, 16));
  for (j = 0; j <= 5; j++) {
    for (i = 1; i <= n; i++) {
      memcpy(b, a, 8);
      memcpy(b + 8, wrapped + 8 + (i - 1) * 8, 8);
      atto_aes_encrypt(&ctx, b, b);
      memcpy(a, b, 8);
      t = (uint64_t)(j * (int)n + (int)i);
      {
        uint64_t av = ((uint64_t)a[0] << 56) | ((uint64_t)a[1] << 48) |
                      ((uint64_t)a[2] << 40) | ((uint64_t)a[3] << 32) |
                      ((uint64_t)a[4] << 24) | ((uint64_t)a[5] << 16) |
                      ((uint64_t)a[6] << 8) | (uint64_t)a[7];
        av ^= t;
        a[0] = (uint8_t)(av >> 56);
        a[1] = (uint8_t)(av >> 48);
        a[2] = (uint8_t)(av >> 40);
        a[3] = (uint8_t)(av >> 32);
        a[4] = (uint8_t)(av >> 24);
        a[5] = (uint8_t)(av >> 16);
        a[6] = (uint8_t)(av >> 8);
        a[7] = (uint8_t)av;
      }
      memcpy(wrapped + 8 + (i - 1) * 8, b + 8, 8);
    }
  }
  memcpy(wrapped, a, 8);

  TEST_ASSERT_EQ_INT(0,
                     wpa_unwrap_gtk(kek, wrapped, 32, gtk, &gtk_len, &key_id));
  TEST_ASSERT_EQ_UINT(16, (unsigned int)gtk_len);
  TEST_ASSERT_EQ_UINT(1, (unsigned int)key_id);
  TEST_ASSERT_EQ_UINT(1, (unsigned int)gtk[0]);
  TEST_ASSERT_EQ_UINT(16, (unsigned int)gtk[15]);
}

void test_wpa(void) {
  test_wpa_pmk_derivation();
  test_wpa_ptk_derivation_and_mic();
  test_wpa_rsn_ie_build_validate();
  test_wpa_gtk_unwrap();
}
