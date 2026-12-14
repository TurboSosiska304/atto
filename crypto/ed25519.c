/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

/*
 * Ed25519 signature verification (RFC 8032).
 *
 * This is an original, verification-only implementation for the atto kernel
 * module loader. It uses a small radix-2^51 field representation and extended
 * Edwards coordinates. No third-party code was copied.
 */

#include <atto/crypto.h>
#include <atto/ed25519.h>
#include <atto/string.h>

typedef struct {
  int64_t v[5];
} fe25519;

typedef struct {
  fe25519 x;
  fe25519 y;
  fe25519 z;
  fe25519 t;
} ge_p3;

typedef struct {
  fe25519 x;
  fe25519 y;
  fe25519 z;
  fe25519 t;
} ge_cached;

static uint64_t load64_le(const uint8_t *p) {
  uint64_t r = 0;
  unsigned int i;

  for (i = 0; i < 8; i++) {
    r |= (uint64_t)p[i] << (8 * i);
  }
  return r;
}

static void fe_0(fe25519 *h) {
  memset(h, 0, sizeof(*h));
}

static void fe_1(fe25519 *h) {
  memset(h, 0, sizeof(*h));
  h->v[0] = 1;
}

static void fe_copy(fe25519 *h, const fe25519 *f) {
  *h = *f;
}

static void fe_carry(fe25519 *h) {
  int64_t c;
  int i;

  for (i = 0; i < 4; i++) {
    c = (h->v[i] + (int64_t)(1ULL << 50)) >> 51;
    h->v[i] -= c * ((int64_t)1 << 51);
    h->v[i + 1] += c;
  }
  c = (h->v[4] + (int64_t)(1ULL << 50)) >> 51;
  h->v[4] -= c * ((int64_t)1 << 51);
  h->v[0] += c * 19;
}
static void fe_add(fe25519 *h, const fe25519 *f, const fe25519 *g) {
  unsigned int i;

  for (i = 0; i < 5; i++) {
    h->v[i] = f->v[i] + g->v[i];
  }
  fe_carry(h);
}

static void fe_sub(fe25519 *h, const fe25519 *f, const fe25519 *g) {
  unsigned int i;

  for (i = 0; i < 5; i++) {
    h->v[i] = f->v[i] - g->v[i];
  }
  fe_carry(h);
}

static void fe_neg(fe25519 *h, const fe25519 *f) {
  unsigned int i;

  for (i = 0; i < 5; i++) {
    h->v[i] = -f->v[i];
  }
}

static void fe_mul(fe25519 *h, const fe25519 *f, const fe25519 *g) {
  /* Schoolbook multiply with reduction mod 2^255-19. */
  __int128 f0 = f->v[0];
  __int128 f1 = f->v[1];
  __int128 f2 = f->v[2];
  __int128 f3 = f->v[3];
  __int128 f4 = f->v[4];
  __int128 g0 = g->v[0];
  __int128 g1 = g->v[1];
  __int128 g2 = g->v[2];
  __int128 g3 = g->v[3];
  __int128 g4 = g->v[4];
  __int128 g1_19 = g1 * 19;
  __int128 g2_19 = g2 * 19;
  __int128 g3_19 = g3 * 19;
  __int128 g4_19 = g4 * 19;
  __int128 h0;
  __int128 h1;
  __int128 h2;
  __int128 h3;
  __int128 h4;
  int64_t c;

  h0 = f0 * g0 + f1 * g4_19 + f2 * g3_19 + f3 * g2_19 + f4 * g1_19;
  h1 = f0 * g1 + f1 * g0 + f2 * g4_19 + f3 * g3_19 + f4 * g2_19;
  h2 = f0 * g2 + f1 * g1 + f2 * g0 + f3 * g4_19 + f4 * g3_19;
  h3 = f0 * g3 + f1 * g2 + f2 * g1 + f3 * g0 + f4 * g4_19;
  h4 = f0 * g4 + f1 * g3 + f2 * g2 + f3 * g1 + f4 * g0;

  c = (int64_t)((h0 + ((__int128)1 << 50)) >> 51);
  h1 += c;
  h0 -= (__int128)c * ((__int128)1 << 51);
  c = (int64_t)((h1 + ((__int128)1 << 50)) >> 51);
  h2 += c;
  h1 -= (__int128)c * ((__int128)1 << 51);
  c = (int64_t)((h2 + ((__int128)1 << 50)) >> 51);
  h3 += c;
  h2 -= (__int128)c * ((__int128)1 << 51);
  c = (int64_t)((h3 + ((__int128)1 << 50)) >> 51);
  h4 += c;
  h3 -= (__int128)c * ((__int128)1 << 51);
  c = (int64_t)((h4 + ((__int128)1 << 50)) >> 51);
  h0 += (__int128)c * 19;
  h4 -= (__int128)c * ((__int128)1 << 51);
  c = (int64_t)((h0 + ((__int128)1 << 50)) >> 51);
  h1 += c;
  h0 -= (__int128)c * ((__int128)1 << 51);

  h->v[0] = (int64_t)h0;
  h->v[1] = (int64_t)h1;
  h->v[2] = (int64_t)h2;
  h->v[3] = (int64_t)h3;
  h->v[4] = (int64_t)h4;
}

static void fe_sq(fe25519 *h, const fe25519 *f) {
  fe_mul(h, f, f);
}

static void fe_reduce(fe25519 *h) {
  /* Full reduction to [0, p-1], p = 2^255 - 19. */
  int64_t q;
  int64_t c;
  int i;

  fe_carry(h);
  /* q = round(h / 2^255) */
  q = (h->v[0] + 19) >> 51;
  q = (h->v[1] + q) >> 51;
  q = (h->v[2] + q) >> 51;
  q = (h->v[3] + q) >> 51;
  q = (h->v[4] + q) >> 51;
  h->v[0] += 19 * q;
  c = h->v[0] >> 51;
  h->v[0] -= c * ((int64_t)1 << 51);
  for (i = 1; i < 5; i++) {
    h->v[i] += c;
    c = h->v[i] >> 51;
    h->v[i] -= c * ((int64_t)1 << 51);
  }
}

static void fe_tobytes(uint8_t s[32], const fe25519 *h) {
  fe25519 t = *h;
  uint64_t t0;
  uint64_t t1;
  uint64_t t2;
  uint64_t t3;
  uint64_t t4;

  fe_reduce(&t);
  t0 = (uint64_t)t.v[0];
  t1 = (uint64_t)t.v[1];
  t2 = (uint64_t)t.v[2];
  t3 = (uint64_t)t.v[3];
  t4 = (uint64_t)t.v[4];

  s[0] = (uint8_t)(t0 >> 0);
  s[1] = (uint8_t)(t0 >> 8);
  s[2] = (uint8_t)(t0 >> 16);
  s[3] = (uint8_t)(t0 >> 24);
  s[4] = (uint8_t)(t0 >> 32);
  s[5] = (uint8_t)(t0 >> 40);
  s[6] = (uint8_t)((t0 >> 48) | (t1 << 3));
  s[7] = (uint8_t)(t1 >> 5);
  s[8] = (uint8_t)(t1 >> 13);
  s[9] = (uint8_t)(t1 >> 21);
  s[10] = (uint8_t)(t1 >> 29);
  s[11] = (uint8_t)(t1 >> 37);
  s[12] = (uint8_t)((t1 >> 45) | (t2 << 6));
  s[13] = (uint8_t)(t2 >> 2);
  s[14] = (uint8_t)(t2 >> 10);
  s[15] = (uint8_t)(t2 >> 18);
  s[16] = (uint8_t)(t2 >> 26);
  s[17] = (uint8_t)(t2 >> 34);
  s[18] = (uint8_t)(t2 >> 42);
  s[19] = (uint8_t)((t2 >> 50) | (t3 << 1));
  s[20] = (uint8_t)(t3 >> 7);
  s[21] = (uint8_t)(t3 >> 15);
  s[22] = (uint8_t)(t3 >> 23);
  s[23] = (uint8_t)(t3 >> 31);
  s[24] = (uint8_t)(t3 >> 39);
  s[25] = (uint8_t)((t3 >> 47) | (t4 << 4));
  s[26] = (uint8_t)(t4 >> 4);
  s[27] = (uint8_t)(t4 >> 12);
  s[28] = (uint8_t)(t4 >> 20);
  s[29] = (uint8_t)(t4 >> 28);
  s[30] = (uint8_t)(t4 >> 36);
  s[31] = (uint8_t)(t4 >> 44);
}

static void fe_frombytes(fe25519 *h, const uint8_t s[32]) {
  int64_t h0 = (int64_t)(load64_le(s) & 0x7ffffffffffffULL);
  int64_t h1 = (int64_t)((load64_le(s + 6) >> 3) & 0x7ffffffffffffULL);
  int64_t h2 = (int64_t)((load64_le(s + 12) >> 6) & 0x7ffffffffffffULL);
  int64_t h3 = (int64_t)((load64_le(s + 19) >> 1) & 0x7ffffffffffffULL);
  int64_t h4 = (int64_t)((load64_le(s + 24) >> 12) & 0x7ffffffffffffULL);

  h->v[0] = h0;
  h->v[1] = h1;
  h->v[2] = h2;
  h->v[3] = h3;
  h->v[4] = h4;
}

static int fe_isnegative(const fe25519 *f) {
  uint8_t s[32];

  fe_tobytes(s, f);
  return s[0] & 1;
}

static int fe_isnonzero(const fe25519 *f) {
  uint8_t s[32];
  static const uint8_t zero[32] = {0};

  fe_tobytes(s, f);
  return memcmp(s, zero, 32) != 0;
}

static void fe_pow22523(fe25519 *out, const fe25519 *z) {
  /* z^((p-5)/8) = z^(2^252 - 3) */
  fe25519 t0;
  fe25519 t1;
  fe25519 t2;
  int i;

  fe_sq(&t0, z);
  fe_sq(&t1, &t0);
  fe_sq(&t1, &t1);
  fe_mul(&t1, z, &t1);
  fe_mul(&t0, &t0, &t1);
  fe_sq(&t0, &t0);
  fe_mul(&t0, &t1, &t0);
  fe_sq(&t1, &t0);
  for (i = 1; i < 5; i++) {
    fe_sq(&t1, &t1);
  }
  fe_mul(&t0, &t1, &t0);
  fe_sq(&t1, &t0);
  for (i = 1; i < 10; i++) {
    fe_sq(&t1, &t1);
  }
  fe_mul(&t1, &t1, &t0);
  fe_sq(&t2, &t1);
  for (i = 1; i < 20; i++) {
    fe_sq(&t2, &t2);
  }
  fe_mul(&t1, &t2, &t1);
  fe_sq(&t1, &t1);
  for (i = 1; i < 10; i++) {
    fe_sq(&t1, &t1);
  }
  fe_mul(&t0, &t1, &t0);
  fe_sq(&t1, &t0);
  for (i = 1; i < 50; i++) {
    fe_sq(&t1, &t1);
  }
  fe_mul(&t1, &t1, &t0);
  fe_sq(&t2, &t1);
  for (i = 1; i < 100; i++) {
    fe_sq(&t2, &t2);
  }
  fe_mul(&t1, &t2, &t1);
  fe_sq(&t1, &t1);
  for (i = 1; i < 50; i++) {
    fe_sq(&t1, &t1);
  }
  fe_mul(&t0, &t1, &t0);
  fe_sq(&t0, &t0);
  fe_sq(&t0, &t0);
  fe_mul(out, &t0, z);
}

static const fe25519 fe_d = {{929955233495203, 466365720129213,
                              1662059464998953, 2033849074728123,
                              1442794654840575}};
static const fe25519 fe_sqrtm1 = {{1718705420411056, 234908883556509,
                                   2233514472574048, 2117202627021982,
                                   765476049583133}};

static void ge_p3_0(ge_p3 *h) {
  fe_0(&h->x);
  fe_1(&h->y);
  fe_1(&h->z);
  fe_0(&h->t);
}

static void ge_p3_to_cached(ge_cached *r, const ge_p3 *p) {
  /* cached: (Y+X, Y-X, Z, 2*d*T) */
  fe_add(&r->x, &p->y, &p->x);
  fe_sub(&r->y, &p->y, &p->x);
  fe_copy(&r->z, &p->z);
  fe_mul(&r->t, &p->t, &fe_d);
  fe_add(&r->t, &r->t, &r->t);
}

static void ge_add(ge_p3 *r, const ge_p3 *p, const ge_cached *q) {
  /* Unified addition in extended coords (add-2008-hwcd). */
  fe25519 a;
  fe25519 b;
  fe25519 c;
  fe25519 d;
  fe25519 e;
  fe25519 f;
  fe25519 g;
  fe25519 h;

  fe_add(&a, &p->y, &p->x);
  fe_sub(&b, &p->y, &p->x);
  fe_mul(&a, &a, &q->x); /* B = (Y1+X1)*(Y2+X2) */
  fe_mul(&b, &b, &q->y); /* A = (Y1-X1)*(Y2-X2) */
  fe_mul(&c, &p->t, &q->t);
  fe_mul(&d, &p->z, &q->z);
  fe_add(&d, &d, &d); /* D = 2*Z1*Z2 */
  fe_sub(&e, &a, &b); /* E = B-A */
  fe_sub(&f, &d, &c); /* F = D-C */
  fe_add(&g, &d, &c); /* G = D+C */
  fe_add(&h, &a, &b); /* H = B+A */
  fe_mul(&r->x, &e, &f);
  fe_mul(&r->y, &g, &h);
  fe_mul(&r->z, &f, &g);
  fe_mul(&r->t, &e, &h);
}

static void ge_double(ge_p3 *r, const ge_p3 *p) {
  fe25519 a;
  fe25519 b;
  fe25519 c;
  fe25519 d;
  fe25519 e;
  fe25519 f;
  fe25519 g;
  fe25519 h;

  fe_sq(&a, &p->x);
  fe_sq(&b, &p->y);
  fe_sq(&c, &p->z);
  fe_add(&c, &c, &c);
  fe_neg(&d, &a);
  fe_add(&e, &p->x, &p->y);
  fe_sq(&e, &e);
  fe_sub(&e, &e, &a);
  fe_sub(&e, &e, &b);
  fe_add(&g, &d, &b);
  fe_sub(&f, &g, &c);
  fe_sub(&h, &d, &b);
  fe_mul(&r->x, &e, &f);
  fe_mul(&r->y, &g, &h);
  fe_mul(&r->z, &f, &g);
  fe_mul(&r->t, &e, &h);
}
static int ge_frombytes_neg_vartime(ge_p3 *h, const uint8_t s[32]) {
  /* Decode point per RFC 8032: y from bytes, x sign from top bit.
   * We recover x and negate it if sign doesn't match (conventional). */
  fe25519 u;
  fe25519 v;
  fe25519 v3;
  fe25519 vxx;
  fe25519 check;
  uint8_t ybytes[32];
  unsigned int i;
  int sign;

  for (i = 0; i < 32; i++) {
    ybytes[i] = s[i];
  }
  sign = (ybytes[31] >> 7) & 1;
  ybytes[31] &= 127;

  fe_frombytes(&h->y, ybytes);
  fe_1(&h->z);
  fe_sq(&u, &h->y);
  fe_mul(&v, &u, &fe_d);
  fe_sub(&u, &u, &h->z); /* u = y^2 - 1 */
  fe_add(&v, &v, &h->z); /* v = d*y^2 + 1 */

  fe_sq(&v3, &v);
  fe_mul(&v3, &v3, &v); /* v^3 */
  fe_sq(&h->x, &v3);
  fe_mul(&h->x, &h->x, &v);
  fe_mul(&h->x, &h->x, &u); /* uv^7 */
  fe_pow22523(&h->x, &h->x);
  fe_mul(&h->x, &h->x, &v3);
  fe_mul(&h->x, &h->x, &u); /* x = uv^3 * (uv^7)^((p-5)/8) */

  fe_sq(&vxx, &h->x);
  fe_mul(&vxx, &vxx, &v);
  fe_sub(&check, &vxx, &u);
  if (fe_isnonzero(&check) != 0) {
    fe_add(&check, &vxx, &u);
    if (fe_isnonzero(&check) != 0) {
      return -1;
    }
    fe_mul(&h->x, &h->x, &fe_sqrtm1);
  }

  if (fe_isnegative(&h->x) != sign) {
    fe_neg(&h->x, &h->x);
  }

  fe_mul(&h->t, &h->x, &h->y);
  return 0;
}
/*
 * Scalar arithmetic mod L.
 * L = 2^252 + 27742317777372353535851937790883648493
 */
static const uint32_t L[8] = {0x5cf5d3edu, 0x5812631au, 0xa2f79cd6u,
                              0x14def9deu, 0x00000000u, 0x00000000u,
                              0x00000000u, 0x10000000u};

static int sc_is_canonical(const uint8_t s[32]) {
  /* Check s < L. s is little-endian. */
  uint32_t v[8];
  int i;

  for (i = 0; i < 8; i++) {
    v[i] = (uint32_t)s[i * 4] | ((uint32_t)s[i * 4 + 1] << 8) |
           ((uint32_t)s[i * 4 + 2] << 16) | ((uint32_t)s[i * 4 + 3] << 24);
  }
  for (i = 7; i >= 0; i--) {
    if (v[i] > L[i]) {
      return 0;
    }
    if (v[i] < L[i]) {
      return 1;
    }
  }
  return 0;
}

static void load32_le_bytes(uint8_t out[32], const uint32_t in[8]) {
  int i;

  for (i = 0; i < 8; i++) {
    out[i * 4] = (uint8_t)in[i];
    out[i * 4 + 1] = (uint8_t)(in[i] >> 8);
    out[i * 4 + 2] = (uint8_t)(in[i] >> 16);
    out[i * 4 + 3] = (uint8_t)(in[i] >> 24);
  }
}

static void sc_reduce64(uint8_t out[32], const uint8_t in[64]) {
  /*
   * Reduce a 512-bit little-endian value mod L.
   * Bitwise double-and-subtract with a 9th carry limb.
   */
  uint32_t rem[9];
  int bit;
  int i;

  for (i = 0; i < 9; i++) {
    rem[i] = 0;
  }

  for (bit = 511; bit >= 0; bit--) {
    uint32_t carry = (uint32_t)((in[bit / 8] >> (bit % 8)) & 1u);
    uint32_t tmp[9];
    int ge = 0;
    int j;

    for (j = 0; j < 9; j++) {
      uint64_t x = ((uint64_t)rem[j] << 1) | (uint64_t)carry;

      tmp[j] = (uint32_t)x;
      carry = (uint32_t)(x >> 32);
    }

    /* compare tmp (9 limbs) with L (8 limbs) */
    if (tmp[8] != 0) {
      ge = 1;
    } else {
      ge = 1;
      for (j = 7; j >= 0; j--) {
        if (tmp[j] > L[j]) {
          ge = 1;
          break;
        }
        if (tmp[j] < L[j]) {
          ge = 0;
          break;
        }
        if (j == 0) {
          ge = 1;
        }
      }
    }

    if (ge) {
      uint32_t borrow = 0;

      for (j = 0; j < 8; j++) {
        uint64_t lj = (uint64_t)L[j] + (uint64_t)borrow;
        uint64_t vj = (uint64_t)tmp[j];

        rem[j] = (uint32_t)(vj - lj);
        borrow = (vj < lj) ? 1u : 0u;
      }
      rem[8] = tmp[8] - borrow;
    } else {
      for (j = 0; j < 9; j++) {
        rem[j] = tmp[j];
      }
    }
  }

  {
    uint32_t rem8[8];

    for (i = 0; i < 8; i++) {
      rem8[i] = rem[i];
    }
    load32_le_bytes(out, rem8);
  }
}
static void ge_p3_to_cached(ge_cached *r, const ge_p3 *p);

static void ge_base_point(ge_p3 *r) {
  static const uint8_t base_compressed[32] = {
      0x58u, 0x66u, 0x66u, 0x66u, 0x66u, 0x66u, 0x66u, 0x66u,
      0x66u, 0x66u, 0x66u, 0x66u, 0x66u, 0x66u, 0x66u, 0x66u,
      0x66u, 0x66u, 0x66u, 0x66u, 0x66u, 0x66u, 0x66u, 0x66u,
      0x66u, 0x66u, 0x66u, 0x66u, 0x66u, 0x66u, 0x66u, 0x66u};
  int rc = ge_frombytes_neg_vartime(r, base_compressed);

  /* Base point must decode; if it doesn't, leave neutral point. */
  if (rc != 0) {
    ge_p3_0(r);
  }
}

static void ge_scalarmult(ge_p3 *r, const uint8_t a[32], const ge_p3 *p) {
  /* Simple double-and-add, MSB to LSB. */
  ge_p3 t = *p;
  ge_cached c;
  int i;
  int seen = 0;

  ge_p3_0(r);
  for (i = 255; i >= 0; i--) {
    int bit = (a[i / 8] >> (i % 8)) & 1;

    if (seen) {
      ge_double(r, r);
    }
    if (bit) {
      if (!seen) {
        *r = t;
        seen = 1;
      } else {
        ge_p3_to_cached(&c, &t);
        ge_add(r, r, &c);
      }
    }
  }
  if (!seen) {
    ge_p3_0(r);
  }
}

static void ge_scalarmult_base(ge_p3 *r, const uint8_t a[32]) {
  ge_p3 base;

  ge_base_point(&base);
  ge_scalarmult(r, a, &base);
}

static int ge_p3_is_canonical(const uint8_t s[32]) {
  /* Check y encoding is canonical (y < p). */
  uint8_t t[32];
  fe25519 y;

  memcpy(t, s, 32);
  t[31] &= 127;
  fe_frombytes(&y, t);
  fe_tobytes(t, &y);
  if ((s[31] & 127) != t[31]) {
    return 0;
  }
  {
    int i;

    for (i = 0; i < 31; i++) {
      if (t[i] != s[i]) {
        return 0;
      }
    }
  }
  return 1;
}
static int ge_p3_equal(const ge_p3 *p, const ge_p3 *q) {
  /* Compare by cross-multiplying: X1*Z2 == X2*Z1 and Y1*Z2 == Y2*Z1 */
  fe25519 a;
  fe25519 b;
  fe25519 c;
  fe25519 d;
  fe25519 t;

  fe_mul(&a, &p->x, &q->z);
  fe_mul(&b, &q->x, &p->z);
  fe_mul(&c, &p->y, &q->z);
  fe_mul(&d, &q->y, &p->z);
  fe_sub(&t, &a, &b);
  if (fe_isnonzero(&t) != 0) {
    return 0;
  }
  fe_sub(&t, &c, &d);
  if (fe_isnonzero(&t) != 0) {
    return 0;
  }
  return 1;
}

int atto_ed25519_verify(const uint8_t public_key[ATTO_ED25519_PUBLIC_KEY_LEN],
                        const void *message, size_t message_len,
                        const uint8_t signature[ATTO_ED25519_SIGNATURE_LEN]) {
  uint8_t hram[64];
  uint8_t reduced[32];
  ge_p3 a;
  ge_p3 r;
  ge_p3 sb;
  ge_p3 ha;
  ge_p3 rha;
  ge_cached a_cached;
  struct atto_sha512_ctx ctx;
  const uint8_t *r_bytes = signature;
  const uint8_t *s_bytes = signature + 32;

  if (public_key == NULL || signature == NULL ||
      (message == NULL && message_len != 0)) {
    return -1;
  }

  if (!ge_p3_is_canonical(public_key) || !ge_p3_is_canonical(r_bytes)) {
    return -1;
  }
  if (!sc_is_canonical(s_bytes)) {
    return -1;
  }

  if (ge_frombytes_neg_vartime(&a, public_key) != 0) {
    return -1;
  }
  if (ge_frombytes_neg_vartime(&r, r_bytes) != 0) {
    return -1;
  }

  atto_sha512_init(&ctx);
  atto_sha512_update(&ctx, r_bytes, 32);
  atto_sha512_update(&ctx, public_key, 32);
  atto_sha512_update(&ctx, message, message_len);
  atto_sha512_final(&ctx, hram);
  sc_reduce64(reduced, hram);

  ge_scalarmult(&ha, reduced, &a);
  ge_scalarmult_base(&sb, s_bytes);
  ge_p3_to_cached(&a_cached, &ha);
  ge_add(&rha, &r, &a_cached);

  if (!ge_p3_equal(&sb, &rha)) {
    return -1;
  }

  return 0;
}
