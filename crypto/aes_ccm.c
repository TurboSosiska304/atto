/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/crypto.h>
#include <atto/string.h>

/*
 * AES-CCM per RFC 3610 with parameters used by IEEE 802.11 CCMP:
 * M = 8 (tag bytes), L = 2 (length bytes), nonce = 13 bytes.
 */

static void xor16(uint8_t *dst, const uint8_t *src) {
  unsigned int i;

  for (i = 0; i < 16; i++) {
    dst[i] ^= src[i];
  }
}

static void build_flag_nonce(uint8_t out[16], uint8_t flags,
                             const uint8_t nonce[13], uint16_t ctr) {
  out[0] = flags;
  memcpy(out + 1, nonce, 13);
  out[14] = (uint8_t)(ctr >> 8);
  out[15] = (uint8_t)(ctr & 0xffu);
}

static void ccm_cbc_mac(const struct atto_aes_ctx *aes, const uint8_t nonce[13],
                        const uint8_t *aad, size_t aad_len, const uint8_t *msg,
                        size_t msg_len, uint8_t tag[16]) {
  uint8_t block[16];
  uint8_t b[16];
  size_t pos;

  /*
   * B_0: flags(1) | nonce(13) | l(m)(2)
   * flags: 64*Adata + 8*((M-2)/2) + (L-1)
   * Adata = aad_len > 0, M=8 => (M-2)/2=3, L=2 => L-1=1
   */
  block[0] = (uint8_t)((aad_len > 0 ? 0x40u : 0x00u) | (3u << 3) | 1u);
  memcpy(block + 1, nonce, 13);
  block[14] = (uint8_t)(msg_len >> 8);
  block[15] = (uint8_t)(msg_len & 0xffu);

  atto_aes_encrypt(aes, block, tag);

  if (aad_len > 0) {
    size_t aad_off = 0;

    memset(b, 0, sizeof(b));
    if (aad_len < 0xff00u) {
      b[0] = (uint8_t)(aad_len >> 8);
      b[1] = (uint8_t)(aad_len & 0xffu);
      pos = 2;
    } else {
      /* not needed for CCMP but keep safe */
      b[0] = 0xff;
      b[1] = 0xfe;
      b[2] = (uint8_t)(aad_len >> 24);
      b[3] = (uint8_t)(aad_len >> 16);
      b[4] = (uint8_t)(aad_len >> 8);
      b[5] = (uint8_t)(aad_len & 0xffu);
      pos = 6;
    }

    while (aad_off < aad_len) {
      size_t take = 16 - pos;

      if (take > aad_len - aad_off) {
        take = aad_len - aad_off;
      }
      memcpy(b + pos, aad + aad_off, take);
      if (pos + take < 16) {
        memset(b + pos + take, 0, 16 - (pos + take));
      }
      xor16(tag, b);
      atto_aes_encrypt(aes, tag, tag);
      aad_off += take;
      pos = 0;
      memset(b, 0, sizeof(b));
    }
  }

  pos = 0;
  while (pos < msg_len) {
    size_t take = msg_len - pos;

    if (take > 16) {
      take = 16;
    }
    memset(b, 0, sizeof(b));
    memcpy(b, msg + pos, take);
    xor16(tag, b);
    atto_aes_encrypt(aes, tag, tag);
    pos += take;
  }
}

static void ccm_ctr(const struct atto_aes_ctx *aes, const uint8_t nonce[13],
                    const uint8_t *in, size_t len, uint8_t *out,
                    uint16_t ctr_start) {
  uint8_t a[16];
  uint8_t s[16];
  uint16_t ctr = ctr_start;
  size_t pos = 0;

  while (pos < len) {
    size_t take = len - pos;
    unsigned int i;

    if (take > 16) {
      take = 16;
    }
    build_flag_nonce(a, 0x01u, nonce, ctr); /* flags: L-1 = 1 */
    atto_aes_encrypt(aes, a, s);
    for (i = 0; i < take; i++) {
      out[pos + i] = in[pos + i] ^ s[i];
    }
    pos += take;
    ctr++;
  }
}

static int ct_eq(const uint8_t *a, const uint8_t *b, size_t len) {
  uint8_t diff = 0;
  size_t i;

  for (i = 0; i < len; i++) {
    diff |= (uint8_t)(a[i] ^ b[i]);
  }
  return diff == 0;
}

int atto_aes_ccm(const uint8_t *key, size_t key_len, const uint8_t nonce[13],
                 const uint8_t *aad, size_t aad_len, const uint8_t *in,
                 size_t in_len, uint8_t *out, size_t out_cap, size_t *out_len,
                 int encrypt) {
  struct atto_aes_ctx aes;
  uint8_t tag[16];
  uint8_t s0[16];
  uint8_t a0[16];
  uint8_t mic[8];

  if (key == NULL || nonce == NULL || out_len == NULL) {
    return -1;
  }
  if (aad_len > 0 && aad == NULL) {
    return -1;
  }
  if (in_len > 0 && in == NULL) {
    return -1;
  }
  if (out_cap > 0 && out == NULL) {
    return -1;
  }
  if (atto_aes_set_key(&aes, key, key_len) != 0) {
    return -1;
  }

  if (encrypt) {
    if (out_cap < in_len + 8) {
      return -1;
    }
    ccm_cbc_mac(&aes, nonce, aad, aad_len, in, in_len, tag);
    build_flag_nonce(a0, 0x01u, nonce, 0);
    atto_aes_encrypt(&aes, a0, s0);
    {
      unsigned int i;
      for (i = 0; i < 8; i++) {
        mic[i] = tag[i] ^ s0[i];
      }
    }
    ccm_ctr(&aes, nonce, in, in_len, out, 1);
    memcpy(out + in_len, mic, 8);
    *out_len = in_len + 8;
    return 0;
  }

  {
    size_t plain_len;
    uint8_t tag2[16];
    uint8_t mic2[8];
    unsigned int i;

    if (in_len < 8) {
      return -1;
    }
    plain_len = in_len - 8;
    if (out_cap < plain_len) {
      return -1;
    }
    ccm_ctr(&aes, nonce, in, plain_len, out, 1);
    ccm_cbc_mac(&aes, nonce, aad, aad_len, out, plain_len, tag2);
    build_flag_nonce(a0, 0x01u, nonce, 0);
    atto_aes_encrypt(&aes, a0, s0);
    for (i = 0; i < 8; i++) {
      mic2[i] = tag2[i] ^ s0[i];
    }
    if (!ct_eq(mic2, in + plain_len, 8)) {
      memset(out, 0, plain_len);
      return -1;
    }
    *out_len = plain_len;
    return 0;
  }
}
