/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/crypto.h>
#include <atto/string.h>

/*
 * AES Key Unwrap (RFC 3394). in_len must be (n+1)*8, n >= 2.
 * out receives n*8 bytes.
 */
int atto_aes_unwrap(const uint8_t *kek, size_t kek_len, const uint8_t *in,
                    size_t in_len, uint8_t *out) {
  struct atto_aes_ctx ctx;
  uint8_t a[8];
  uint8_t b[16];
  size_t n;
  int i;
  int j;
  uint64_t t;

  if (in_len < 24 || (in_len % 8) != 0) {
    return -1;
  }
  if (atto_aes_set_key(&ctx, kek, kek_len) != 0) {
    return -1;
  }
  n = (in_len / 8) - 1;
  if (n > 32) {
    return -1;
  }

  memcpy(a, in, 8);
  memcpy(out, in + 8, n * 8);

  for (j = 5; j >= 0; j--) {
    for (i = (int)n; i >= 1; i--) {
      t = (uint64_t)((size_t)j * n + (size_t)i) ^ ((uint64_t)a[7] | ((uint64_t)a[6] << 8) |
                                    ((uint64_t)a[5] << 16) |
                                    ((uint64_t)a[4] << 24) |
                                    ((uint64_t)a[3] << 32) |
                                    ((uint64_t)a[2] << 40) |
                                    ((uint64_t)a[1] << 48) |
                                    ((uint64_t)a[0] << 56));
      a[7] = (uint8_t)(t & 0xffu);
      a[6] = (uint8_t)((t >> 8) & 0xffu);
      a[5] = (uint8_t)((t >> 16) & 0xffu);
      a[4] = (uint8_t)((t >> 24) & 0xffu);
      a[3] = (uint8_t)((t >> 32) & 0xffu);
      a[2] = (uint8_t)((t >> 40) & 0xffu);
      a[1] = (uint8_t)((t >> 48) & 0xffu);
      a[0] = (uint8_t)((t >> 56) & 0xffu);
      memcpy(b, a, 8);
      memcpy(b + 8, out + ((size_t)i - 1) * 8, 8);
      atto_aes_decrypt(&ctx, b, b);
      memcpy(a, b, 8);
      memcpy(out + ((size_t)i - 1) * 8, b + 8, 8);
    }
  }

  /* AIV */
  for (i = 0; i < 8; i++) {
    if (a[i] != 0xa6u) {
      memset(out, 0, n * 8);
      memset(a, 0, sizeof(a));
      memset(b, 0, sizeof(b));
      return -1;
    }
  }
  memset(a, 0, sizeof(a));
  memset(b, 0, sizeof(b));
  return 0;
}
