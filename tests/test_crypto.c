/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/crypto.h>
#include <atto/string.h>

#include "test.h"

static int hex_eq(const uint8_t *buf, size_t len, const char *hex) {
  static const char digits[] = "0123456789abcdef";
  size_t i;

  for (i = 0; i < len; i++) {
    char hi = digits[(buf[i] >> 4) & 0x0fu];
    char lo = digits[buf[i] & 0x0fu];

    if (hex[i * 2] != hi || hex[i * 2 + 1] != lo) {
      return 0;
    }
  }
  return hex[len * 2] == '\0';
}

void test_sha1_vectors(void) {
  uint8_t out[ATTO_SHA1_DIGEST_LEN];

  atto_sha1("", 0, out);
  TEST_ASSERT(hex_eq(out, 20, "da39a3ee5e6b4b0d3255bfef95601890afd80709"));

  atto_sha1("abc", 3, out);
  TEST_ASSERT(hex_eq(out, 20, "a9993e364706816aba3e25717850c26c9cd0d89d"));

  {
    const char *msg =
        "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";
    atto_sha1(msg, 56, out);
    TEST_ASSERT(hex_eq(out, 20, "84983e441c3bd26ebaae4aa1f95129e5e54670f1"));
  }
}

void test_hmac_sha1_rfc2202(void) {
  uint8_t key[64];
  uint8_t out[ATTO_SHA1_DIGEST_LEN];

  memset(key, 0x0b, 20);
  atto_hmac_sha1(key, 20, "Hi There", 8, out);
  TEST_ASSERT(hex_eq(out, 20, "b617318655057264e28bc0b6fb378c8ef146be00"));

  {
    const uint8_t k[] = "Jefe";
    atto_hmac_sha1(k, 4, "what do ya want for nothing?", 28, out);
    TEST_ASSERT(hex_eq(out, 20, "effcdf6ae5eb2fa2d27416d5f184df9c259a7c79"));
  }
}

void test_pbkdf2_sha1_rfc6070(void) {
  uint8_t out[20];
  int rc;

  rc = atto_pbkdf2_sha1("password", 8, (const uint8_t *)"salt", 4, 1, out, 20);
  TEST_ASSERT_EQ_INT(0, rc);
  TEST_ASSERT(hex_eq(out, 20, "0c60c80f961f0e71f3a9b524af6012062fe037a6"));

  rc = atto_pbkdf2_sha1("password", 8, (const uint8_t *)"salt", 4, 2, out, 20);
  TEST_ASSERT_EQ_INT(0, rc);
  TEST_ASSERT(hex_eq(out, 20, "ea6c014dc72d6f8ccd1ed92ace1d41f0d8de8957"));
}

void test_prf_sha1_basic(void) {
  /* PRF-PTK: key="key", label="label", data="data" produces deterministic 64
   * bytes */
  uint8_t out[64];
  uint8_t out2[64];
  int rc;

  rc = atto_prf_sha1((const uint8_t *)"key", 3, "label",
                     (const uint8_t *)"data", 4, out, sizeof(out));
  TEST_ASSERT_EQ_INT(0, rc);
  rc = atto_prf_sha1((const uint8_t *)"key", 3, "label",
                     (const uint8_t *)"data", 4, out2, sizeof(out2));
  TEST_ASSERT_EQ_INT(0, rc);
  TEST_ASSERT(memcmp(out, out2, sizeof(out)) == 0);
  /* different label -> different output */
  rc = atto_prf_sha1((const uint8_t *)"key", 3, "other",
                     (const uint8_t *)"data", 4, out2, sizeof(out2));
  TEST_ASSERT_EQ_INT(0, rc);
  TEST_ASSERT(memcmp(out, out2, sizeof(out)) != 0);
}

void test_aes128_fips197(void) {
  /* FIPS 197 Appendix C.1 */
  static const uint8_t key[16] = {0x00u, 0x01u, 0x02u, 0x03u, 0x04u, 0x05u,
                                  0x06u, 0x07u, 0x08u, 0x09u, 0x0au, 0x0bu,
                                  0x0cu, 0x0du, 0x0eu, 0x0fu};
  static const uint8_t pt[16] = {0x00u, 0x11u, 0x22u, 0x33u, 0x44u, 0x55u,
                                 0x66u, 0x77u, 0x88u, 0x99u, 0xaau, 0xbbu,
                                 0xccu, 0xddu, 0xeeu, 0xffu};
  static const uint8_t ct[16] = {0x69u, 0xc4u, 0xe0u, 0xd8u, 0x6au, 0x7bu,
                                 0x04u, 0x30u, 0xd8u, 0xcdu, 0xb7u, 0x80u,
                                 0x70u, 0xb4u, 0xc5u, 0x5au};
  struct atto_aes_ctx ctx;
  uint8_t out[16];
  uint8_t dec[16];

  TEST_ASSERT_EQ_INT(0, atto_aes_set_key(&ctx, key, 16));
  atto_aes_encrypt(&ctx, pt, out);
  TEST_ASSERT(memcmp(out, ct, 16) == 0);
  atto_aes_decrypt(&ctx, ct, dec);
  TEST_ASSERT(memcmp(dec, pt, 16) == 0);
}

void test_aes_ccm_rfc3610(void) {
  /* RFC 3610 Packet Vector #1 */
  static const uint8_t key[16] = {0xc0u, 0xc1u, 0xc2u, 0xc3u, 0xc4u, 0xc5u,
                                  0xc6u, 0xc7u, 0xc8u, 0xc9u, 0xcau, 0xcbu,
                                  0xccu, 0xcdu, 0xceu, 0xcfu};
  static const uint8_t nonce[13] = {0x00u, 0x00u, 0x00u, 0x03u, 0x02u,
                                    0x01u, 0x00u, 0xa0u, 0xa1u, 0xa2u,
                                    0xa3u, 0xa4u, 0xa5u};
  static const uint8_t aad[8] = {0x00u, 0x01u, 0x02u, 0x03u,
                                 0x04u, 0x05u, 0x06u, 0x07u};
  static const uint8_t plain[23] = {0x08u, 0x09u, 0x0au, 0x0bu, 0x0cu, 0x0du,
                                    0x0eu, 0x0fu, 0x10u, 0x11u, 0x12u, 0x13u,
                                    0x14u, 0x15u, 0x16u, 0x17u, 0x18u, 0x19u,
                                    0x1au, 0x1bu, 0x1cu, 0x1du, 0x1eu};
  static const uint8_t cipher[31] = {
      0x58u, 0x8cu, 0x97u, 0x9au, 0x61u, 0xc6u, 0x63u, 0xd2u,
      0xf0u, 0x66u, 0xd0u, 0xc2u, 0xc0u, 0xf9u, 0x89u, 0x80u,
      0x6du, 0x5fu, 0x6bu, 0x61u, 0xdau, 0xc3u, 0x84u, 0x17u,
      0xe8u, 0xd1u, 0x2cu, 0xfdu, 0xf9u, 0x26u, 0xe0u};
  uint8_t out[64];
  uint8_t dec[64];
  size_t out_len = 0;
  int rc;

  rc = atto_aes_ccm(key, 16, nonce, aad, sizeof(aad), plain, sizeof(plain), out,
                    sizeof(out), &out_len, 1);
  TEST_ASSERT_EQ_INT(0, rc);
  TEST_ASSERT_EQ_UINT((unsigned int)(sizeof(plain) + 8), (unsigned int)out_len);
  TEST_ASSERT(memcmp(out, cipher, sizeof(cipher)) == 0);

  rc = atto_aes_ccm(key, 16, nonce, aad, sizeof(aad), out, out_len, dec,
                    sizeof(dec), &out_len, 0);
  TEST_ASSERT_EQ_INT(0, rc);
  TEST_ASSERT_EQ_UINT((unsigned int)sizeof(plain), (unsigned int)out_len);
  TEST_ASSERT(memcmp(dec, plain, sizeof(plain)) == 0);

  /* tamper MIC */
  out[out_len + 7] ^= 0x01u;
  rc = atto_aes_ccm(key, 16, nonce, aad, sizeof(aad), out, sizeof(plain) + 8,
                    dec, sizeof(dec), &out_len, 0);
  TEST_ASSERT(rc != 0);
}

void test_aes_key_wrap_rfc3394(void) {
  /*
   * AES-128 key wrap vector (RFC 3394 / NIST KW), verified against
   * Python cryptography aes_key_wrap/unwrap.
   */
  static const uint8_t kek[16] = {0x00u, 0x01u, 0x02u, 0x03u, 0x04u, 0x05u,
                                  0x06u, 0x07u, 0x08u, 0x09u, 0x0au, 0x0bu,
                                  0x0cu, 0x0du, 0x0eu, 0x0fu};
  static const uint8_t wrapped[24] = {0x1fu, 0xa6u, 0x8bu, 0x0au, 0x81u, 0x12u,
                                      0xb4u, 0x47u, 0xaeu, 0xf3u, 0x4bu, 0xd8u,
                                      0xfbu, 0x5au, 0x7bu, 0x82u, 0x9du, 0x3eu,
                                      0x86u, 0x23u, 0x71u, 0xd2u, 0xcfu, 0xe5u};
  static const uint8_t plain[16] = {0x00u, 0x11u, 0x22u, 0x33u, 0x44u, 0x55u,
                                    0x66u, 0x77u, 0x88u, 0x99u, 0xaau, 0xbbu,
                                    0xccu, 0xddu, 0xeeu, 0xffu};
  uint8_t out[16];
  int rc;

  rc = atto_aes_unwrap(kek, sizeof(kek), wrapped, sizeof(wrapped), out);
  TEST_ASSERT_EQ_INT(0, rc);
  TEST_ASSERT(memcmp(out, plain, sizeof(plain)) == 0);
}

void test_crypto(void) {
  test_sha1_vectors();
  test_hmac_sha1_rfc2202();
  test_pbkdf2_sha1_rfc6070();
  test_prf_sha1_basic();
  test_aes128_fips197();
  test_aes_ccm_rfc3610();
  test_aes_key_wrap_rfc3394();
}
