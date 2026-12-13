/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/ed25519.h>
#include <atto/string.h>

#include "test.h"

static int hex_nibble(char c) {
  if (c >= '0' && c <= '9') {
    return c - '0';
  }
  if (c >= 'a' && c <= 'f') {
    return c - 'a' + 10;
  }
  if (c >= 'A' && c <= 'F') {
    return c - 'A' + 10;
  }
  return -1;
}

static void hex_to_bytes(uint8_t *out, const char *hex) {
  size_t i = 0;

  while (hex[0] != '\0' && hex[1] != '\0') {
    int hi = hex_nibble(hex[0]);
    int lo = hex_nibble(hex[1]);

    out[i++] = (uint8_t)((hi << 4) | lo);
    hex += 2;
  }
}

static void test_ed25519_rfc8032_empty(void) {
  uint8_t pk[32];
  uint8_t sig[64];
  const char *pk_hex = "d75a980182b10ab7d54bfed3c964073a"
                       "0ee172f3daa62325af021a68f707511a";
  const char *sig_hex = "e5564300c360ac729086e2cc806e828a"
                        "84877f1eb8e5d974d873e06522490155"
                        "5fb8821590a33bacc61e39701cf9b46b"
                        "d25bf5f0595bbe24655141438e7a100b";

  hex_to_bytes(pk, pk_hex);
  hex_to_bytes(sig, sig_hex);
  TEST_ASSERT_EQ_INT(0, atto_ed25519_verify(pk, "", 0, sig));
}

static void test_ed25519_rfc8032_one_byte(void) {
  uint8_t pk[32];
  uint8_t sig[64];
  uint8_t msg[1] = {0x72u};
  const char *pk_hex = "3d4017c3e843895a92b70aa74d1b7ebc"
                       "9c982ccf2ec4968cc0cd55f12af4660c";
  const char *sig_hex = "92a009a9f0d4cab8720e820b5f642540"
                        "a2b27b5416503f8fb3762223ebdb69da"
                        "085ac1e43e15996e458f3613d0f11d8c"
                        "387b2eaeb4302aeeb00d291612bb0c00";

  hex_to_bytes(pk, pk_hex);
  hex_to_bytes(sig, sig_hex);
  TEST_ASSERT_EQ_INT(0, atto_ed25519_verify(pk, msg, sizeof(msg), sig));
}

static void test_ed25519_rfc8032_two_bytes(void) {
  uint8_t pk[32];
  uint8_t sig[64];
  uint8_t msg[2] = {0xafu, 0x82u};
  const char *pk_hex = "fc51cd8e6218a1a38da47ed00230f058"
                       "0816ed13ba3303ac5deb911548908025";
  const char *sig_hex = "6291d657deec24024827e69c3abe01a3"
                        "0ce548a284743a445e3680d7db5ac3ac"
                        "18ff9b538d16f290ae67f760984dc659"
                        "4a7c15e9716ed28dc027beceea1ec40a";

  hex_to_bytes(pk, pk_hex);
  hex_to_bytes(sig, sig_hex);
  TEST_ASSERT_EQ_INT(0, atto_ed25519_verify(pk, msg, sizeof(msg), sig));
}

static void test_ed25519_rejects_bad_signature(void) {
  uint8_t pk[32];
  uint8_t sig[64];
  uint8_t msg[1] = {0x72u};
  const char *pk_hex = "3d4017c3e843895a92b70aa74d1b7ebc"
                       "9c982ccf2ec4968cc0cd55f12af4660c";
  const char *sig_hex = "92a009a9f0d4cab8720e820b5f642540"
                        "a2b27b5416503f8fb3762223ebdb69da"
                        "085ac1e43e15996e458f3613d0f11d8c"
                        "387b2eaeb4302aeeb00d291612bb0c00";

  hex_to_bytes(pk, pk_hex);
  hex_to_bytes(sig, sig_hex);
  sig[0] ^= 0x01u;
  TEST_ASSERT_EQ_INT(-1, atto_ed25519_verify(pk, msg, sizeof(msg), sig));
}

static void test_ed25519_rejects_wrong_message(void) {
  uint8_t pk[32];
  uint8_t sig[64];
  uint8_t msg[1] = {0x73u};
  const char *pk_hex = "3d4017c3e843895a92b70aa74d1b7ebc"
                       "9c982ccf2ec4968cc0cd55f12af4660c";
  const char *sig_hex = "92a009a9f0d4cab8720e820b5f642540"
                        "a2b27b5416503f8fb3762223ebdb69da"
                        "085ac1e43e15996e458f3613d0f11d8c"
                        "387b2eaeb4302aeeb00d291612bb0c00";

  hex_to_bytes(pk, pk_hex);
  hex_to_bytes(sig, sig_hex);
  TEST_ASSERT_EQ_INT(-1, atto_ed25519_verify(pk, msg, sizeof(msg), sig));
}

static void test_ed25519_rejects_wrong_pubkey(void) {
  uint8_t pk[32];
  uint8_t sig[64];
  uint8_t msg[1] = {0x72u};
  const char *pk_hex = "d75a980182b10ab7d54bfed3c964073a"
                       "0ee172f3daa62325af021a68f707511a";
  const char *sig_hex = "92a009a9f0d4cab8720e820b5f642540"
                        "a2b27b5416503f8fb3762223ebdb69da"
                        "085ac1e43e15996e458f3613d0f11d8c"
                        "387b2eaeb4302aeeb00d291612bb0c00";

  hex_to_bytes(pk, pk_hex);
  hex_to_bytes(sig, sig_hex);
  TEST_ASSERT_EQ_INT(-1, atto_ed25519_verify(pk, msg, sizeof(msg), sig));
}

void test_ed25519(void) {
  test_ed25519_rfc8032_empty();
  test_ed25519_rfc8032_one_byte();
  test_ed25519_rfc8032_two_bytes();
  test_ed25519_rejects_bad_signature();
  test_ed25519_rejects_wrong_message();
  test_ed25519_rejects_wrong_pubkey();
}
