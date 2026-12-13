/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#pragma once

#include <stddef.h>
#include <stdint.h>

#define ATTO_SHA1_DIGEST_LEN 20U
#define ATTO_SHA1_BLOCK_LEN 64U
#define ATTO_SHA256_DIGEST_LEN 32U
#define ATTO_SHA256_BLOCK_LEN 64U
#define ATTO_SHA512_DIGEST_LEN 64U
#define ATTO_SHA512_BLOCK_LEN 128U
#define ATTO_AES_BLOCK_LEN 16U
#define ATTO_AES128_KEY_LEN 16U
#define ATTO_AES256_KEY_LEN 32U

struct atto_sha1_ctx {
  uint32_t h[5];
  uint64_t count;
  uint8_t buf[ATTO_SHA1_BLOCK_LEN];
  size_t buf_len;
};

void atto_sha1_init(struct atto_sha1_ctx *ctx);
void atto_sha1_update(struct atto_sha1_ctx *ctx, const void *data, size_t len);
void atto_sha1_final(struct atto_sha1_ctx *ctx,
                     uint8_t out[ATTO_SHA1_DIGEST_LEN]);
void atto_sha1(const void *data, size_t len, uint8_t out[ATTO_SHA1_DIGEST_LEN]);

struct atto_sha256_ctx {
  uint32_t h[8];
  uint64_t count;
  uint8_t buf[ATTO_SHA256_BLOCK_LEN];
  size_t buf_len;
};

void atto_sha256_init(struct atto_sha256_ctx *ctx);
void atto_sha256_update(struct atto_sha256_ctx *ctx, const void *data,
                        size_t len);
void atto_sha256_final(struct atto_sha256_ctx *ctx,
                       uint8_t out[ATTO_SHA256_DIGEST_LEN]);
void atto_sha256(const void *data, size_t len,
                 uint8_t out[ATTO_SHA256_DIGEST_LEN]);

struct atto_sha512_ctx {
  uint64_t h[8];
  uint64_t count[2];
  uint8_t buf[ATTO_SHA512_BLOCK_LEN];
  size_t buf_len;
};

void atto_sha512_init(struct atto_sha512_ctx *ctx);
void atto_sha512_update(struct atto_sha512_ctx *ctx, const void *data,
                        size_t len);
void atto_sha512_final(struct atto_sha512_ctx *ctx,
                       uint8_t out[ATTO_SHA512_DIGEST_LEN]);
void atto_sha512(const void *data, size_t len,
                 uint8_t out[ATTO_SHA512_DIGEST_LEN]);

void atto_hmac_sha1(const uint8_t *key, size_t key_len, const void *data,
                    size_t len, uint8_t out[ATTO_SHA1_DIGEST_LEN]);

/* PBKDF2-HMAC-SHA1 (RFC 2898). out_len may be any size > 0. */
int atto_pbkdf2_sha1(const char *pass, size_t pass_len, const uint8_t *salt,
                     size_t salt_len, uint32_t iterations, uint8_t *out,
                     size_t out_len);

/* WPA/IEEE 802.11 PRF (HMAC-SHA1), used for PTK derivation. */
int atto_prf_sha1(const uint8_t *key, size_t key_len, const char *label,
                  const uint8_t *data, size_t data_len, uint8_t *out,
                  size_t out_len);

struct atto_aes_ctx {
  uint32_t rk[60];
  unsigned int nr;
};

int atto_aes_set_key(struct atto_aes_ctx *ctx, const uint8_t *key,
                     size_t key_len);
void atto_aes_encrypt(const struct atto_aes_ctx *ctx, const uint8_t in[16],
                      uint8_t out[16]);
void atto_aes_decrypt(const struct atto_aes_ctx *ctx, const uint8_t in[16],
                      uint8_t out[16]);

/* AES key unwrap (RFC 3394). Returns 0 on success (ICV valid). */
int atto_aes_unwrap(const uint8_t *kek, size_t kek_len, const uint8_t *in,
                    size_t in_len, uint8_t *out);

/*
 * AES-CCM (RFC 3610) as used by IEEE 802.11 CCMP:
 * - L = 2, M = 8, nonce length = 13
 * encrypt=1 produces ciphertext||MIC (out_len = in_len + 8).
 * encrypt=0 verifies MIC and produces plaintext (out_len = in_len - 8).
 * Returns 0 on success.
 */
int atto_aes_ccm(const uint8_t *key, size_t key_len, const uint8_t nonce[13],
                 const uint8_t *aad, size_t aad_len, const uint8_t *in,
                 size_t in_len, uint8_t *out, size_t out_cap, size_t *out_len,
                 int encrypt);
