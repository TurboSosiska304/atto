/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/apkg.h>

#include <stdio.h>
#include <string.h>

static int hex_val(char c) {
  if (c >= '0' && c <= '9')
    return c - '0';
  if (c >= 'a' && c <= 'f')
    return c - 'a' + 10;
  if (c >= 'A' && c <= 'F')
    return c - 'A' + 10;
  return -1;
}

int apkg_hex_encode(const uint8_t *in, size_t len, char *out, size_t out_cap) {
  static const char digits[] = "0123456789abcdef";
  size_t i;

  if (out_cap < len * 2 + 1)
    return -1;
  for (i = 0; i < len; i++) {
    out[i * 2] = digits[(in[i] >> 4) & 0x0fu];
    out[i * 2 + 1] = digits[in[i] & 0x0fu];
  }
  out[len * 2] = '\0';
  return 0;
}

int apkg_hex_decode(const char *hex, uint8_t *out, size_t out_cap) {
  size_t n = strlen(hex);
  size_t i;

  if ((n % 2) != 0 || out_cap < n / 2)
    return -1;
  for (i = 0; i < n / 2; i++) {
    int hi = hex_val(hex[i * 2]);
    int lo = hex_val(hex[i * 2 + 1]);
    if (hi < 0 || lo < 0)
      return -1;
    out[i] = (uint8_t)((hi << 4) | lo);
  }
  return (int)(n / 2);
}

static void put_u32le(uint8_t *p, uint32_t v) {
  p[0] = (uint8_t)(v & 0xffu);
  p[1] = (uint8_t)((v >> 8) & 0xffu);
  p[2] = (uint8_t)((v >> 16) & 0xffu);
  p[3] = (uint8_t)((v >> 24) & 0xffu);
}

static void put_u64le(uint8_t *p, uint64_t v) {
  put_u32le(p, (uint32_t)(v & 0xffffffffu));
  put_u32le(p + 4, (uint32_t)(v >> 32));
}

static uint32_t get_u32le(const uint8_t *p) {
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
         ((uint32_t)p[3] << 24);
}

static uint64_t get_u64le(const uint8_t *p) {
  return (uint64_t)get_u32le(p) | ((uint64_t)get_u32le(p + 4) << 32);
}

int apkg_parse_header(const uint8_t *buf, size_t len, struct apkg_header *out) {
  if (buf == NULL || out == NULL || len < APKG_HEADER_SIZE)
    return -1;
  memset(out, 0, sizeof(*out));
  memcpy(out->magic, buf, 8);
  if (memcmp(out->magic, APKG_MAGIC, APKG_MAGIC_LEN) != 0)
    return -1;
  out->version = get_u32le(buf + 8);
  out->header_size = get_u32le(buf + 12);
  out->manifest_size = get_u64le(buf + 16);
  out->payload_size = get_u64le(buf + 24);
  out->signature_size = get_u32le(buf + 32);
  out->flags = get_u32le(buf + 36);
  if (out->version != APKG_VERSION)
    return -1;
  if (out->header_size != APKG_HEADER_SIZE)
    return -1;
  if (out->signature_size != APKG_SIG_LEN)
    return -1;
  if (out->flags != 0)
    return -1;
  /* reserved must be zero */
  {
    size_t i;
    for (i = 40; i < 64; i++) {
      if (buf[i] != 0)
        return -1;
    }
  }
  return 0;
}

int apkg_header_encode(const struct apkg_header *hdr,
                       uint8_t out[APKG_HEADER_SIZE]) {
  if (hdr == NULL || out == NULL)
    return -1;
  memset(out, 0, APKG_HEADER_SIZE);
  memcpy(out, APKG_MAGIC, APKG_MAGIC_LEN);
  put_u32le(out + 8, hdr->version);
  put_u32le(out + 12, hdr->header_size);
  put_u64le(out + 16, hdr->manifest_size);
  put_u64le(out + 24, hdr->payload_size);
  put_u32le(out + 32, hdr->signature_size);
  put_u32le(out + 36, hdr->flags);
  return 0;
}

int apkg_signing_payload(const uint8_t manifest_sha256[APKG_HASH_LEN],
                         const uint8_t payload_sha256[APKG_HASH_LEN],
                         uint64_t manifest_size, uint64_t payload_size,
                         char *out, size_t out_cap, size_t *out_len) {
  char mh[65];
  char ph[65];
  int n;

  if (apkg_hex_encode(manifest_sha256, APKG_HASH_LEN, mh, sizeof(mh)) != 0)
    return -1;
  if (apkg_hex_encode(payload_sha256, APKG_HASH_LEN, ph, sizeof(ph)) != 0)
    return -1;
  n = snprintf(out, out_cap,
               "ATPKG-SIGN-V1\n"
               "manifest-sha256=%s\n"
               "payload-sha256=%s\n"
               "manifest-size=%llu\n"
               "payload-size=%llu\n",
               mh, ph, (unsigned long long)manifest_size,
               (unsigned long long)payload_size);
  if (n < 0 || (size_t)n >= out_cap)
    return -1;
  if (out_len != NULL)
    *out_len = (size_t)n;
  return 0;
}

int apkg_path_is_safe(const char *path) {
  const char *p;
  size_t len;

  if (path == NULL)
    return 0;
  len = strlen(path);
  if (len == 0 || len >= APKG_MAX_PATH)
    return 0;
  if (path[0] == '/' || path[0] == '\\')
    return 0;
  if (path[len - 1] == '/')
    return 0;
  /* no backslashes, no NUL (strlen already), no .. segments, no empty segments
   */
  for (p = path; *p != '\0'; p++) {
    if (*p == '\\')
      return 0;
    if ((unsigned char)*p < 0x20)
      return 0;
  }
  p = path;
  while (*p != '\0') {
    const char *seg = p;
    size_t slen = 0;
    while (p[slen] != '\0' && p[slen] != '/')
      slen++;
    if (slen == 0)
      return 0; /* empty segment // or leading handled */
    if (slen == 1 && seg[0] == '.')
      return 0;
    if (slen == 2 && seg[0] == '.' && seg[1] == '.')
      return 0;
    p += slen;
    if (*p == '/')
      p++;
  }
  return 1;
}

static int parse_u64(const char *s, uint64_t *out) {
  uint64_t v = 0;
  size_t i;

  if (s == NULL || s[0] == '\0')
    return -1;
  for (i = 0; s[i] != '\0'; i++) {
    if (s[i] < '0' || s[i] > '9')
      return -1;
    if (v > (UINT64_MAX - (uint64_t)(s[i] - '0')) / 10)
      return -1;
    v = v * 10 + (uint64_t)(s[i] - '0');
  }
  *out = v;
  return 0;
}

static int parse_u32(const char *s, uint32_t *out) {
  uint64_t v;
  if (parse_u64(s, &v) != 0 || v > 0xffffffffu)
    return -1;
  *out = (uint32_t)v;
  return 0;
}

static void trim_line_end(char *s) {
  size_t n = strlen(s);
  while (n > 0 && (s[n - 1] == '\n' || s[n - 1] == '\r')) {
    s[n - 1] = '\0';
    n--;
  }
}

static int split_first(char *line, char **key, char **val) {
  char *sp = strchr(line, ' ');
  if (sp == NULL)
    return -1;
  *sp = '\0';
  *key = line;
  *val = sp + 1;
  return 0;
}

int apkg_manifest_parse(const char *text, size_t len, struct apkg_manifest *m) {
  size_t off = 0;
  int saw_fmt = 0;
  char buf[1024];

  if (text == NULL || m == NULL)
    return -1;
  memset(m, 0, sizeof(*m));

  while (off < len) {
    size_t line_len = 0;
    char *line;
    char *key;
    char *val;

    while (off + line_len < len && text[off + line_len] != '\n')
      line_len++;
    if (line_len >= sizeof(buf))
      return -1;
    memcpy(buf, text + off, line_len);
    buf[line_len] = '\0';
    trim_line_end(buf);
    off += line_len;
    if (off < len && text[off] == '\n')
      off++;
    line = buf;
    if (line[0] == '\0')
      continue;

    if (!saw_fmt) {
      if (strcmp(line, APKG_MANIFEST_FMT) != 0)
        return -1;
      saw_fmt = 1;
      continue;
    }

    if (split_first(line, &key, &val) != 0)
      return -1;

    if (strcmp(key, "name") == 0) {
      if (strlen(val) == 0 || strlen(val) >= sizeof(m->name))
        return -1;
      strncpy(m->name, val, sizeof(m->name) - 1);
    } else if (strcmp(key, "version") == 0) {
      if (strlen(val) == 0 || strlen(val) >= sizeof(m->version))
        return -1;
      strncpy(m->version, val, sizeof(m->version) - 1);
    } else if (strcmp(key, "arch") == 0) {
      if (strlen(val) >= sizeof(m->arch))
        return -1;
      strncpy(m->arch, val, sizeof(m->arch) - 1);
    } else if (strcmp(key, "summary") == 0) {
      strncpy(m->summary, val, sizeof(m->summary) - 1);
    } else if (strcmp(key, "payload_sha256") == 0) {
      if (strlen(val) != 64)
        return -1;
      strncpy(m->payload_sha256_hex, val, sizeof(m->payload_sha256_hex) - 1);
    } else if (strcmp(key, "payload_size") == 0) {
      if (parse_u64(val, &m->payload_size) != 0)
        return -1;
    } else if (strcmp(key, "depend") == 0) {
      /* depend <name> [op version] */
      struct apkg_dep *d;
      char *p = val;
      char *name = p;
      char *op = NULL;
      char *ver = NULL;
      char *sp;

      if (m->dep_count >= APKG_MAX_DEPS)
        return -1;
      d = &m->deps[m->dep_count];
      memset(d, 0, sizeof(*d));
      sp = strchr(p, ' ');
      if (sp != NULL) {
        *sp = '\0';
        op = sp + 1;
        sp = strchr(op, ' ');
        if (sp != NULL) {
          *sp = '\0';
          ver = sp + 1;
        }
      }
      if (strlen(name) == 0 || strlen(name) >= sizeof(d->name))
        return -1;
      strncpy(d->name, name, sizeof(d->name) - 1);
      if (op != NULL && op[0] != '\0') {
        if (ver == NULL)
          return -1;
        if (strcmp(op, "=") != 0 && strcmp(op, ">=") != 0 &&
            strcmp(op, "<=") != 0)
          return -1;
        strncpy(d->op, op, sizeof(d->op) - 1);
        if (strlen(ver) >= sizeof(d->version))
          return -1;
        strncpy(d->version, ver, sizeof(d->version) - 1);
      }
      m->dep_count++;
    } else if (strcmp(key, "file") == 0 || strcmp(key, "dir") == 0 ||
               strcmp(key, "symlink") == 0) {
      struct apkg_file_entry *f;
      if (m->file_count >= APKG_MAX_FILES)
        return -1;
      f = &m->files[m->file_count];
      memset(f, 0, sizeof(*f));
      if (strcmp(key, "dir") == 0) {
        /* dir <mode> <path> */
        char *sp = strchr(val, ' ');
        uint32_t mode;
        if (sp == NULL)
          return -1;
        *sp = '\0';
        if (parse_u32(val, &mode) != 0)
          return -1;
        f->type = APKG_FILE_DIR;
        f->mode = mode;
        if (!apkg_path_is_safe(sp + 1))
          return -1;
        strncpy(f->path, sp + 1, sizeof(f->path) - 1);
      } else if (strcmp(key, "symlink") == 0) {
        /* symlink <mode> <target> <path> */
        char *p = val;
        char *sp = strchr(p, ' ');
        char *target;
        char *path;
        uint32_t mode;
        if (sp == NULL)
          return -1;
        *sp = '\0';
        if (parse_u32(p, &mode) != 0)
          return -1;
        target = sp + 1;
        sp = strchr(target, ' ');
        if (sp == NULL)
          return -1;
        *sp = '\0';
        path = sp + 1;
        if (strlen(target) == 0 || strlen(target) >= sizeof(f->link_target))
          return -1;
        if (!apkg_path_is_safe(path))
          return -1;
        f->type = APKG_FILE_SYM;
        f->mode = mode;
        strncpy(f->link_target, target, sizeof(f->link_target) - 1);
        strncpy(f->path, path, sizeof(f->path) - 1);
      } else {
        /* file <mode> <size> <sha256> <path> */
        char *p = val;
        char *sp;
        uint32_t mode;
        uint64_t size;
        char *hash;
        char *path;
        sp = strchr(p, ' ');
        if (sp == NULL)
          return -1;
        *sp = '\0';
        if (parse_u32(p, &mode) != 0)
          return -1;
        p = sp + 1;
        sp = strchr(p, ' ');
        if (sp == NULL)
          return -1;
        *sp = '\0';
        if (parse_u64(p, &size) != 0)
          return -1;
        hash = sp + 1;
        sp = strchr(hash, ' ');
        if (sp == NULL)
          return -1;
        *sp = '\0';
        path = sp + 1;
        if (strlen(hash) != 64)
          return -1;
        if (apkg_hex_decode(hash, f->sha256, sizeof(f->sha256)) != 32)
          return -1;
        if (!apkg_path_is_safe(path))
          return -1;
        f->type = APKG_FILE_REG;
        f->mode = mode;
        f->size = size;
        strncpy(f->path, path, sizeof(f->path) - 1);
      }
      m->file_count++;
    } else {
      return -1;
    }
  }

  if (!saw_fmt)
    return -1;
  if (m->name[0] == '\0' || m->version[0] == '\0')
    return -1;
  if (m->arch[0] == '\0')
    return -1;
  if (m->payload_sha256_hex[0] == '\0')
    return -1;
  return 0;
}

#include <atto/crypto.h>

int apkg_sha256_hex(const void *data, size_t len, char out[65]) {
  uint8_t digest[ATTO_SHA256_DIGEST_LEN];
  atto_sha256(data, len, digest);
  return apkg_hex_encode(digest, ATTO_SHA256_DIGEST_LEN, out, 65);
}

static uint64_t parse_octal(const char *s, size_t n) {
  uint64_t v = 0;
  size_t i;
  for (i = 0; i < n && s[i] != '\0'; i++) {
    if (s[i] < '0' || s[i] > '7')
      break;
    v = (v << 3) + (uint64_t)(s[i] - '0');
  }
  return v;
}

static size_t tar_name_len(const char *s, size_t n) {
  size_t i;
  for (i = 0; i < n; i++) {
    if (s[i] == '\0')
      return i;
  }
  return n;
}

static int tar_is_zero(const uint8_t *b, size_t n) {
  size_t i;
  for (i = 0; i < n; i++) {
    if (b[i] != 0)
      return 0;
  }
  return 1;
}

static uint32_t tar_checksum(const uint8_t *hdr) {
  uint32_t sum = 0;
  size_t i;
  for (i = 0; i < 512; i++) {
    if (i >= 148 && i < 156)
      sum += 32;
    else
      sum += hdr[i];
  }
  return sum;
}

int apkg_tar_next(const uint8_t *buf, size_t len, size_t *off,
                  struct apkg_tar_entry *out, const uint8_t **data) {
  const uint8_t *h;
  uint32_t csum;
  uint32_t want;
  size_t nlen;
  size_t plen;
  size_t name_len;
  uint64_t size;
  size_t data_off;
  size_t padded;

  if (buf == NULL || off == NULL || out == NULL)
    return -1;
  if (*off > len)
    return -1;
  if (*off == len)
    return 1;
  if (len - *off < 512)
    return -1;
  h = buf + *off;
  if (tar_is_zero(h, 512)) {
    /* end marker: two zero blocks, but accept one */
    *off += 512;
    if (*off + 512 <= len && tar_is_zero(buf + *off, 512))
      *off += 512;
    return 1;
  }

  memset(out, 0, sizeof(*out));
  nlen = tar_name_len((const char *)h, 100);
  plen = tar_name_len((const char *)h + 345, 155);
  if (plen > 0) {
    if (plen + 1 + nlen >= sizeof(out->name))
      return -1;
    memcpy(out->name, h + 345, plen);
    out->name[plen] = '/';
    memcpy(out->name + plen + 1, h, nlen);
    out->name[plen + 1 + nlen] = '\0';
  } else {
    if (nlen >= sizeof(out->name))
      return -1;
    memcpy(out->name, h, nlen);
    out->name[nlen] = '\0';
  }
  name_len = strlen(out->name);
  if (name_len == 0)
    return -1;

  out->mode = (uint32_t)parse_octal((const char *)h + 100, 8);
  size = parse_octal((const char *)h + 124, 12);
  csum = (uint32_t)parse_octal((const char *)h + 148, 8);
  want = tar_checksum(h);
  if (csum != want)
    return -1;
  out->typeflag = (char)h[156];
  if (out->typeflag == '\0')
    out->typeflag = '0';
  out->size = size;
  /* linkname */
  {
    size_t l = tar_name_len((const char *)h + 157, 100);
    if (l >= sizeof(out->linkname))
      return -1;
    memcpy(out->linkname, h + 157, l);
    out->linkname[l] = '\0';
  }

  data_off = *off + 512;
  padded = (size_t)((size + 511ULL) & ~511ULL);
  if (padded > len - data_off)
    return -1;
  if (data != NULL)
    *data = buf + data_off;
  *off = data_off + padded;
  return 0;
}

static int ver_num(const char **p, long *out) {
  long v = 0;
  int any = 0;
  while (**p >= '0' && **p <= '9') {
    any = 1;
    if (v > 100000000)
      v = 100000000;
    v = v * 10 + (**p - '0');
    (*p)++;
  }
  if (!any)
    return -1;
  *out = v;
  return 0;
}

int apkg_version_cmp(const char *a, const char *b) {
  const char *pa = a;
  const char *pb = b;

  if (pa == NULL)
    pa = "";
  if (pb == NULL)
    pb = "";

  while (*pa != '\0' || *pb != '\0') {
    long va = 0;
    long vb = 0;

    if (*pa == '.')
      pa++;
    if (*pb == '.')
      pb++;
    if (*pa == '\0' && *pb == '\0')
      break;
    if (*pa == '\0')
      va = 0;
    else if (ver_num(&pa, &va) != 0) {
      /* non-numeric suffix: compare lexically */
      return strcmp(pa, pb);
    }
    if (*pb == '\0')
      vb = 0;
    else if (ver_num(&pb, &vb) != 0) {
      return strcmp(pa, pb);
    }
    if (va < vb)
      return -1;
    if (va > vb)
      return 1;
  }
  return 0;
}

int apkg_dep_satisfied(const char *have_version, const char *op,
                       const char *want_version) {
  int cmp;

  if (op == NULL || op[0] == '\0')
    return 1;
  cmp = apkg_version_cmp(have_version, want_version);
  if (strcmp(op, "=") == 0)
    return cmp == 0;
  if (strcmp(op, ">=") == 0)
    return cmp >= 0;
  if (strcmp(op, "<=") == 0)
    return cmp <= 0;
  return 0;
}
