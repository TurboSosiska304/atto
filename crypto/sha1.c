/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/crypto.h>
#include <atto/string.h>

static uint32_t rotl32(uint32_t v, unsigned int n) {
  return (v << n) | (v >> (32u - n));
}

static uint32_t rd_be32(const uint8_t *p) {
  return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
         ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

static void wr_be32(uint8_t *p, uint32_t v) {
  p[0] = (uint8_t)(v >> 24);
  p[1] = (uint8_t)(v >> 16);
  p[2] = (uint8_t)(v >> 8);
  p[3] = (uint8_t)v;
}

static void wr_be64(uint8_t *p, uint64_t v) {
  wr_be32(p, (uint32_t)(v >> 32));
  wr_be32(p + 4, (uint32_t)v);
}

static void sha1_transform(struct atto_sha1_ctx *ctx, const uint8_t block[64]) {
  uint32_t w[80];
  uint32_t a;
  uint32_t b;
  uint32_t c;
  uint32_t d;
  uint32_t e;
  unsigned int i;

  for (i = 0; i < 16; i++) {
    w[i] = rd_be32(block + i * 4);
  }
  for (i = 16; i < 80; i++) {
    w[i] = rotl32(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
  }

  a = ctx->h[0];
  b = ctx->h[1];
  c = ctx->h[2];
  d = ctx->h[3];
  e = ctx->h[4];

  for (i = 0; i < 80; i++) {
    uint32_t f;
    uint32_t k;

    if (i < 20) {
      f = (b & c) | ((~b) & d);
      k = 0x5a827999u;
    } else if (i < 40) {
      f = b ^ c ^ d;
      k = 0x6ed9eba1u;
    } else if (i < 60) {
      f = (b & c) | (b & d) | (c & d);
      k = 0x8f1bbcdcu;
    } else {
      f = b ^ c ^ d;
      k = 0xca62c1d6u;
    }

    {
      uint32_t temp = rotl32(a, 5) + f + e + k + w[i];

      e = d;
      d = c;
      c = rotl32(b, 30);
      b = a;
      a = temp;
    }
  }

  ctx->h[0] += a;
  ctx->h[1] += b;
  ctx->h[2] += c;
  ctx->h[3] += d;
  ctx->h[4] += e;
}

void atto_sha1_init(struct atto_sha1_ctx *ctx) {
  ctx->h[0] = 0x67452301u;
  ctx->h[1] = 0xefcdab89u;
  ctx->h[2] = 0x98badcfeu;
  ctx->h[3] = 0x10325476u;
  ctx->h[4] = 0xc3d2e1f0u;
  ctx->count = 0;
  ctx->buf_len = 0;
}

void atto_sha1_update(struct atto_sha1_ctx *ctx, const void *data, size_t len) {
  const uint8_t *p = (const uint8_t *)data;

  ctx->count += (uint64_t)len * 8u;
  while (len > 0) {
    size_t take = 64u - ctx->buf_len;

    if (take > len) {
      take = len;
    }
    memcpy(ctx->buf + ctx->buf_len, p, take);
    ctx->buf_len += take;
    p += take;
    len -= take;
    if (ctx->buf_len == 64) {
      sha1_transform(ctx, ctx->buf);
      ctx->buf_len = 0;
    }
  }
}

void atto_sha1_final(struct atto_sha1_ctx *ctx,
                     uint8_t out[ATTO_SHA1_DIGEST_LEN]) {
  uint8_t block[64];
  uint64_t bit_count = ctx->count;
  size_t i;

  block[0] = 0x80;
  memset(block + 1, 0, 63);
  if (ctx->buf_len > 55) {
    memcpy(ctx->buf + ctx->buf_len, block, 64 - ctx->buf_len);
    sha1_transform(ctx, ctx->buf);
    memset(ctx->buf, 0, 56);
  } else {
    memcpy(ctx->buf + ctx->buf_len, block, 56 - ctx->buf_len);
  }
  wr_be64(ctx->buf + 56, bit_count);
  sha1_transform(ctx, ctx->buf);
  for (i = 0; i < 5; i++) {
    wr_be32(out + i * 4, ctx->h[i]);
  }
}

void atto_sha1(const void *data, size_t len,
               uint8_t out[ATTO_SHA1_DIGEST_LEN]) {
  struct atto_sha1_ctx ctx;

  atto_sha1_init(&ctx);
  atto_sha1_update(&ctx, data, len);
  atto_sha1_final(&ctx, out);
}

void atto_hmac_sha1(const uint8_t *key, size_t key_len, const void *data,
                    size_t len, uint8_t out[ATTO_SHA1_DIGEST_LEN]) {
  uint8_t kpad[ATTO_SHA1_BLOCK_LEN];
  uint8_t tk[ATTO_SHA1_DIGEST_LEN];
  struct atto_sha1_ctx ctx;
  size_t i;

  if (key_len > ATTO_SHA1_BLOCK_LEN) {
    atto_sha1(key, key_len, tk);
    key = tk;
    key_len = ATTO_SHA1_DIGEST_LEN;
  }

  memset(kpad, 0x36, sizeof(kpad));
  for (i = 0; i < key_len; i++) {
    kpad[i] ^= key[i];
  }
  atto_sha1_init(&ctx);
  atto_sha1_update(&ctx, kpad, sizeof(kpad));
  atto_sha1_update(&ctx, data, len);
  atto_sha1_final(&ctx, out);

  memset(kpad, 0x5c, sizeof(kpad));
  for (i = 0; i < key_len; i++) {
    kpad[i] ^= key[i];
  }
  atto_sha1_init(&ctx);
  atto_sha1_update(&ctx, kpad, sizeof(kpad));
  atto_sha1_update(&ctx, out, ATTO_SHA1_DIGEST_LEN);
  atto_sha1_final(&ctx, out);

  memset(kpad, 0, sizeof(kpad));
  memset(tk, 0, sizeof(tk));
}

static void xor_buf(uint8_t *dst, const uint8_t *src, size_t len) {
  size_t i;

  for (i = 0; i < len; i++) {
    dst[i] ^= src[i];
  }
}

int atto_pbkdf2_sha1(const char *pass, size_t pass_len, const uint8_t *salt,
                     size_t salt_len, uint32_t iterations, uint8_t *out,
                     size_t out_len) {
  uint8_t u[ATTO_SHA1_DIGEST_LEN];
  uint8_t t[ATTO_SHA1_DIGEST_LEN];
  uint8_t block[ATTO_SHA1_BLOCK_LEN + 4];
  uint32_t blk;
  size_t pos = 0;

  if (iterations == 0 || out == NULL || pass == NULL) {
    return -1;
  }
  if (salt_len > ATTO_SHA1_BLOCK_LEN) {
    return -1;
  }

  blk = 1;
  while (pos < out_len) {
    size_t n = out_len - pos;
    uint32_t j;

    if (n > ATTO_SHA1_DIGEST_LEN) {
      n = ATTO_SHA1_DIGEST_LEN;
    }
    memcpy(block, salt, salt_len);
    block[salt_len + 0] = (uint8_t)(blk >> 24);
    block[salt_len + 1] = (uint8_t)(blk >> 16);
    block[salt_len + 2] = (uint8_t)(blk >> 8);
    block[salt_len + 3] = (uint8_t)blk;
    atto_hmac_sha1((const uint8_t *)pass, pass_len, block, salt_len + 4, u);
    memcpy(t, u, ATTO_SHA1_DIGEST_LEN);
    for (j = 1; j < iterations; j++) {
      atto_hmac_sha1((const uint8_t *)pass, pass_len, u, ATTO_SHA1_DIGEST_LEN,
                     u);
      xor_buf(t, u, ATTO_SHA1_DIGEST_LEN);
    }
    memcpy(out + pos, t, n);
    pos += n;
    blk++;
  }

  memset(u, 0, sizeof(u));
  memset(t, 0, sizeof(t));
  memset(block, 0, sizeof(block));
  return 0;
}

int atto_prf_sha1(const uint8_t *key, size_t key_len, const char *label,
                  const uint8_t *data, size_t data_len, uint8_t *out,
                  size_t out_len) {
  uint8_t buf[128];
  uint8_t digest[ATTO_SHA1_DIGEST_LEN];
  size_t label_len = 0;
  size_t pos = 0;
  uint8_t counter = 0;

  while (label[label_len] != '\0') {
    label_len++;
  }
  if (label_len + 1 + data_len + 1 > sizeof(buf)) {
    return -1;
  }
  memcpy(buf, label, label_len);
  buf[label_len] = 0;
  memcpy(buf + label_len + 1, data, data_len);
  buf[label_len + 1 + data_len] = 0;

  while (pos < out_len) {
    size_t n = out_len - pos;
    size_t msg_len = label_len + 1 + data_len + 1;

    buf[msg_len] = counter;
    if (n > ATTO_SHA1_DIGEST_LEN) {
      n = ATTO_SHA1_DIGEST_LEN;
    }
    atto_hmac_sha1(key, key_len, buf, msg_len + 1, digest);
    memcpy(out + pos, digest, n);
    pos += n;
    counter++;
  }

  memset(buf, 0, sizeof(buf));
  memset(digest, 0, sizeof(digest));
  return 0;
}
