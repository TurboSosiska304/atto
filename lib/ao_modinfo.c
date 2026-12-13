/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/ao.h>
#include <atto/crypto.h>
#include <atto/errno.h>
#include <atto/string.h>

static uint16_t rd_le16(const uint8_t *p) {
  return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static uint32_t rd_le32(const uint8_t *p) {
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
         ((uint32_t)p[3] << 24);
}

uint32_t ao_crc32(const void *data, size_t len) {
  /* CRC32/ISO-HDLC (Ethernet), reflected, init/final xor 0xffffffff. */
  const uint8_t *p = (const uint8_t *)data;
  uint32_t crc = 0xffffffffu;
  size_t i;

  for (i = 0; i < len; i++) {
    uint32_t c = (crc ^ p[i]) & 0xffu;
    uint32_t j;

    for (j = 0; j < 8; j++) {
      c = (c >> 1) ^ (0xedb88320u & (0u - (c & 1u)));
    }
    crc = (crc >> 8) ^ c;
  }
  return crc ^ 0xffffffffu;
}

static int str_off_ok(uint32_t off, uint32_t strtab_off, uint32_t strtab_size,
                      uint32_t section_size) {
  uint32_t end;

  if (off == 0) {
    return 1;
  }
  if (strtab_size == 0) {
    return 0;
  }
  if (off < strtab_off) {
    return 0;
  }
  end = strtab_off + strtab_size;
  if (off >= end || end > section_size) {
    return 0;
  }
  return 1;
}

static int str_in_tab(const char *strtab, uint32_t strtab_size, uint32_t off,
                      const char **out) {
  uint32_t i;

  if (off == 0) {
    *out = NULL;
    return 1;
  }
  if (off >= strtab_size) {
    return 0;
  }
  for (i = off; i < strtab_size; i++) {
    if (strtab[i] == '\0') {
      *out = strtab + off;
      return 1;
    }
  }
  return 0;
}

static int is_ascii_lower(char c) {
  return c >= 'a' && c <= 'z';
}

static int is_ascii_digit(char c) {
  return c >= '0' && c <= '9';
}

static int is_name_char(char c) {
  return is_ascii_lower(c) || is_ascii_digit(c) || c == '_' || c == '-';
}

static int valid_module_name(const char *s) {
  size_t n = 0;

  if (s == NULL || !is_ascii_lower(s[0])) {
    return 0;
  }
  while (s[n] != '\0') {
    if (n >= 31) {
      return 0;
    }
    if (!is_name_char(s[n])) {
      return 0;
    }
    n++;
  }
  return n >= 1;
}

static int parse_u32_dec(const char *s, uint32_t *out) {
  uint32_t v = 0;
  size_t i = 0;

  if (s == NULL || s[0] == '\0') {
    return 0;
  }
  if (s[0] == '0' && s[1] != '\0') {
    return 0;
  }
  while (s[i] != '\0') {
    uint32_t d;

    if (!is_ascii_digit(s[i])) {
      return 0;
    }
    d = (uint32_t)(s[i] - '0');
    if (v > (UINT32_MAX - d) / 10u) {
      return 0;
    }
    v = v * 10u + d;
    i++;
  }
  *out = v;
  return 1;
}

static int version_matches(const char *s, uint32_t maj, uint32_t min,
                           uint32_t pat) {
  char buf[48];
  size_t i = 0;
  size_t j = 0;
  uint32_t v[3];
  int part = 0;

  if (s == NULL) {
    return 0;
  }
  while (s[i] != '\0') {
    if (i >= sizeof(buf) - 1) {
      return 0;
    }
    buf[i] = s[i];
    i++;
  }
  buf[i] = '\0';

  for (part = 0; part < 3; part++) {
    char tmp[16];
    size_t k = 0;

    while (buf[j] != '\0' && buf[j] != '.') {
      if (k >= sizeof(tmp) - 1) {
        return 0;
      }
      tmp[k++] = buf[j++];
    }
    tmp[k] = '\0';
    if (!parse_u32_dec(tmp, &v[part])) {
      return 0;
    }
    if (part < 2) {
      if (buf[j] != '.') {
        return 0;
      }
      j++;
    } else {
      if (buf[j] != '\0') {
        return 0;
      }
    }
  }
  return v[0] == maj && v[1] == min && v[2] == pat;
}
static uint32_t hdr_u32(const uint8_t *p, size_t off) {
  return rd_le32(p + off);
}

static uint16_t hdr_u16(const uint8_t *p, size_t off) {
  return rd_le16(p + off);
}

int ao_modinfo_parse(const void *buf, size_t len, struct ao_modinfo_view *out) {
  const uint8_t *p = (const uint8_t *)buf;
  struct atto_modinfo_header hdr;
  uint32_t crc;
  uint32_t crc_off;
  const char *strtab;
  size_t i;

  if (p == NULL || out == NULL) {
    return -EINVAL;
  }
  memset(out, 0, sizeof(*out));
  if (len < sizeof(struct atto_modinfo_header)) {
    return -ENOEXEC;
  }

  hdr.magic = hdr_u32(p, 0);
  hdr.header_version = hdr_u16(p, 4);
  hdr.header_size = hdr_u16(p, 6);
  hdr.abi_version = hdr_u32(p, 8);
  hdr.module_version_major = hdr_u32(p, 12);
  hdr.module_version_minor = hdr_u32(p, 16);
  hdr.module_version_patch = hdr_u32(p, 20);
  hdr.flags = hdr_u32(p, 24);
  hdr.name_off = hdr_u32(p, 28);
  hdr.version_off = hdr_u32(p, 32);
  hdr.license_off = hdr_u32(p, 36);
  hdr.author_off = hdr_u32(p, 40);
  hdr.description_off = hdr_u32(p, 44);
  hdr.build_id_off = hdr_u32(p, 48);
  hdr.dep_count = hdr_u32(p, 52);
  hdr.dep_off = hdr_u32(p, 56);
  hdr.export_count = hdr_u32(p, 60);
  hdr.export_off = hdr_u32(p, 64);
  hdr.init_symbol_off = hdr_u32(p, 68);
  hdr.exit_symbol_off = hdr_u32(p, 72);
  hdr.strtab_off = hdr_u32(p, 76);
  hdr.strtab_size = hdr_u32(p, 80);
  hdr.section_size = hdr_u32(p, 84);
  hdr.crc32 = hdr_u32(p, 88);

  if (hdr.magic != ATTO_MODINFO_MAGIC) {
    return -ENOEXEC;
  }
  if (hdr.header_version != ATTO_MODINFO_VERSION) {
    return -EINVAL;
  }
  if (hdr.header_size < sizeof(struct atto_modinfo_header)) {
    return -EINVAL;
  }
  if (hdr.header_size > len) {
    return -ENOEXEC;
  }
  if (hdr.abi_version != ATTO_MODINFO_ABI_VERSION) {
    return -EPROTONOSUPPORT;
  }
  if ((hdr.flags & ~ATTO_MODINFO_F_KNOWN_MASK) != 0) {
    return -EINVAL;
  }
  if (hdr.section_size != (uint32_t)len) {
    return -EINVAL;
  }
  if (hdr.strtab_off > len || hdr.strtab_size > len - hdr.strtab_off) {
    return -EINVAL;
  }
  if (hdr.strtab_size == 0) {
    return -EINVAL;
  }
  strtab = (const char *)(p + hdr.strtab_off);
  if (strtab[0] != '\0' || strtab[hdr.strtab_size - 1] != '\0') {
    return -EINVAL;
  }

  crc_off = 88;
  {
    uint8_t tmp[4] = {0, 0, 0, 0};
    uint32_t c = 0xffffffffu;
    size_t j;

    for (j = 0; j < len; j++) {
      uint8_t byte = p[j];

      if (j >= crc_off && j < crc_off + 4) {
        byte = tmp[j - crc_off];
      }
      {
        uint32_t x = (c ^ byte) & 0xffu;
        uint32_t k;

        for (k = 0; k < 8; k++) {
          x = (x >> 1) ^ (0xedb88320u & (0u - (x & 1u)));
        }
        c = (c >> 8) ^ x;
      }
    }
    crc = c ^ 0xffffffffu;
  }
  if (crc != hdr.crc32) {
    return -EINVAL;
  }

  if (hdr.name_off == 0 || hdr.version_off == 0 || hdr.license_off == 0) {
    return -EINVAL;
  }
  if (!str_off_ok(hdr.name_off, hdr.strtab_off, hdr.strtab_size,
                  hdr.section_size) ||
      !str_off_ok(hdr.version_off, hdr.strtab_off, hdr.strtab_size,
                  hdr.section_size) ||
      !str_off_ok(hdr.license_off, hdr.strtab_off, hdr.strtab_size,
                  hdr.section_size) ||
      !str_off_ok(hdr.author_off, hdr.strtab_off, hdr.strtab_size,
                  hdr.section_size) ||
      !str_off_ok(hdr.description_off, hdr.strtab_off, hdr.strtab_size,
                  hdr.section_size) ||
      !str_off_ok(hdr.build_id_off, hdr.strtab_off, hdr.strtab_size,
                  hdr.section_size) ||
      !str_off_ok(hdr.init_symbol_off, hdr.strtab_off, hdr.strtab_size,
                  hdr.section_size) ||
      !str_off_ok(hdr.exit_symbol_off, hdr.strtab_off, hdr.strtab_size,
                  hdr.section_size)) {
    return -EINVAL;
  }

  if (!str_in_tab(strtab, hdr.strtab_size, hdr.name_off - hdr.strtab_off,
                  &out->name) ||
      !str_in_tab(strtab, hdr.strtab_size, hdr.version_off - hdr.strtab_off,
                  &out->version) ||
      !str_in_tab(strtab, hdr.strtab_size, hdr.license_off - hdr.strtab_off,
                  &out->license)) {
    return -EINVAL;
  }
  if (!str_in_tab(strtab, hdr.strtab_size,
                  hdr.author_off == 0 ? 0 : hdr.author_off - hdr.strtab_off,
                  &out->author) ||
      !str_in_tab(
          strtab, hdr.strtab_size,
          hdr.description_off == 0 ? 0 : hdr.description_off - hdr.strtab_off,
          &out->description) ||
      !str_in_tab(strtab, hdr.strtab_size,
                  hdr.build_id_off == 0 ? 0 : hdr.build_id_off - hdr.strtab_off,
                  &out->build_id) ||
      !str_in_tab(
          strtab, hdr.strtab_size,
          hdr.init_symbol_off == 0 ? 0 : hdr.init_symbol_off - hdr.strtab_off,
          &out->init_symbol) ||
      !str_in_tab(
          strtab, hdr.strtab_size,
          hdr.exit_symbol_off == 0 ? 0 : hdr.exit_symbol_off - hdr.strtab_off,
          &out->exit_symbol)) {
    return -EINVAL;
  }

  if (!valid_module_name(out->name)) {
    return -EINVAL;
  }
  if (!version_matches(out->version, hdr.module_version_major,
                       hdr.module_version_minor, hdr.module_version_patch)) {
    return -EINVAL;
  }

  if (hdr.dep_count > AO_MAX_DEPS || hdr.export_count > AO_MAX_EXPORTS) {
    return -EINVAL;
  }
  if (hdr.dep_count > 0) {
    size_t need = (size_t)hdr.dep_count * sizeof(struct atto_modinfo_dep);

    if (hdr.dep_off > len || need > len - hdr.dep_off) {
      return -EINVAL;
    }
  }
  if (hdr.export_count > 0) {
    size_t need = (size_t)hdr.export_count * sizeof(struct atto_modinfo_export);

    if (hdr.export_off > len || need > len - hdr.export_off) {
      return -EINVAL;
    }
  }

  for (i = 0; i < hdr.dep_count; i++) {
    const uint8_t *dp = p + hdr.dep_off + i * sizeof(struct atto_modinfo_dep);
    uint32_t name_off = rd_le32(dp + 0);
    uint32_t flags = rd_le32(dp + 16);
    const char *name;

    if (flags != 0) {
      return -EINVAL;
    }
    if (!str_off_ok(name_off, hdr.strtab_off, hdr.strtab_size,
                    hdr.section_size) ||
        !str_in_tab(strtab, hdr.strtab_size, name_off - hdr.strtab_off,
                    &name) ||
        !valid_module_name(name)) {
      return -EINVAL;
    }
  }

  for (i = 0; i < hdr.export_count; i++) {
    const uint8_t *ep =
        p + hdr.export_off + i * sizeof(struct atto_modinfo_export);
    uint32_t name_off = rd_le32(ep + 0);
    uint32_t tag_off = rd_le32(ep + 4);
    uint32_t flags = rd_le32(ep + 8);
    const char *name;
    const char *tag;
    size_t j;

    if (flags != 0) {
      return -EINVAL;
    }
    if (!str_off_ok(name_off, hdr.strtab_off, hdr.strtab_size,
                    hdr.section_size) ||
        !str_off_ok(tag_off, hdr.strtab_off, hdr.strtab_size,
                    hdr.section_size) ||
        !str_in_tab(strtab, hdr.strtab_size, name_off - hdr.strtab_off,
                    &name) ||
        !str_in_tab(strtab, hdr.strtab_size, tag_off - hdr.strtab_off, &tag) ||
        name == NULL || tag == NULL) {
      return -EINVAL;
    }
    /* Basic export name check: same charset as symbols. */
    {
      size_t n = 0;

      if (!(name[0] == '_' || (name[0] >= 'A' && name[0] <= 'Z') ||
            (name[0] >= 'a' && name[0] <= 'z'))) {
        return -EINVAL;
      }
      while (name[n] != '\0') {
        char c = name[n];

        if (n >= 127) {
          return -ENAMETOOLONG;
        }
        if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
              (c >= '0' && c <= '9') || c == '_' || c == '.')) {
          return -EINVAL;
        }
        n++;
      }
    }
    /* ABI tag must be atto-<abi_version> for v1. */
    {
      const char expected[] = "atto-1";

      if (strcmp(tag, expected) != 0) {
        return -EINVAL;
      }
    }
    for (j = 0; j < i; j++) {
      const uint8_t *ep2 =
          p + hdr.export_off + j * sizeof(struct atto_modinfo_export);
      uint32_t name2 = rd_le32(ep2 + 0);
      const char *n2;

      if (str_in_tab(strtab, hdr.strtab_size, name2 - hdr.strtab_off, &n2) &&
          n2 != NULL && strcmp(n2, name) == 0) {
        return -EEXIST;
      }
    }
  }

  out->hdr = (const struct atto_modinfo_header *)p; /* view over buffer */
  out->deps = hdr.dep_count == 0
                  ? NULL
                  : (const struct atto_modinfo_dep *)(p + hdr.dep_off);
  out->exports = hdr.export_count == 0
                     ? NULL
                     : (const struct atto_modinfo_export *)(p + hdr.export_off);
  out->strtab = strtab;
  out->strtab_size = hdr.strtab_size;
  return 0;
}

int ao_modsig_parse(const void *buf, size_t len,
                    const struct atto_modsig_header **out_hdr,
                    const uint8_t **key_id, const uint8_t **sig,
                    const uint8_t **payload_hash) {
  const uint8_t *p = (const uint8_t *)buf;
  uint32_t magic;
  uint16_t header_version;
  uint16_t header_size;
  uint32_t hash_algo;
  uint32_t sig_algo;
  uint32_t key_id_len;
  uint32_t key_id_off;
  uint32_t sig_len;
  uint32_t sig_off;
  uint32_t payload_hash_len;
  uint32_t payload_hash_off;
  uint32_t section_size;

  if (p == NULL || out_hdr == NULL || key_id == NULL || sig == NULL ||
      payload_hash == NULL) {
    return -EINVAL;
  }
  *out_hdr = NULL;
  *key_id = NULL;
  *sig = NULL;
  *payload_hash = NULL;
  if (len < sizeof(struct atto_modsig_header)) {
    return -EINVAL;
  }

  magic = rd_le32(p + 0);
  header_version = rd_le16(p + 4);
  header_size = rd_le16(p + 6);
  hash_algo = rd_le32(p + 8);
  sig_algo = rd_le32(p + 12);
  key_id_len = rd_le32(p + 16);
  key_id_off = rd_le32(p + 20);
  sig_len = rd_le32(p + 24);
  sig_off = rd_le32(p + 28);
  payload_hash_len = rd_le32(p + 32);
  payload_hash_off = rd_le32(p + 36);
  section_size = rd_le32(p + 40);

  if (magic != ATTO_MODSIG_MAGIC) {
    return -EINVAL;
  }
  if (header_version != ATTO_MODSIG_VERSION) {
    return -EINVAL;
  }
  if (header_size < sizeof(struct atto_modsig_header) || header_size > len) {
    return -EINVAL;
  }
  if (section_size != (uint32_t)len) {
    return -EINVAL;
  }
  if (hash_algo != ATTO_MODSIG_HASH_SHA256) {
    return -ENOSYS;
  }
  if (sig_algo != ATTO_MODSIG_SIG_ED25519) {
    return -ENOSYS;
  }
  if (key_id_len == 0 || sig_len != 64 || payload_hash_len != 32) {
    return -EINVAL;
  }
  if (key_id_off > len || key_id_len > len - key_id_off) {
    return -EINVAL;
  }
  if (sig_off > len || sig_len > len - sig_off) {
    return -EINVAL;
  }
  if (payload_hash_off > len || payload_hash_len > len - payload_hash_off) {
    return -EINVAL;
  }

  *out_hdr = (const struct atto_modsig_header *)p;
  *key_id = p + key_id_off;
  *sig = p + sig_off;
  *payload_hash = p + payload_hash_off;
  return 0;
}

void ao_hash_elf_zeroed_sig(const void *elf, size_t elf_len, size_t sig_off,
                                size_t sig_size,
                                uint8_t out[ATTO_SHA256_DIGEST_LEN]) {
  const uint8_t *p = (const uint8_t *)elf;
  struct atto_sha256_ctx ctx;
  static const uint8_t zeros[256];
  size_t pos = 0;

  atto_sha256_init(&ctx);
  while (pos < elf_len) {
    size_t chunk = elf_len - pos;

    if (pos >= sig_off && pos < sig_off + sig_size) {
      size_t remain = sig_off + sig_size - pos;

      if (chunk > remain) {
        chunk = remain;
      }
      while (chunk > 0) {
        size_t z = chunk > sizeof(zeros) ? sizeof(zeros) : chunk;

        atto_sha256_update(&ctx, zeros, z);
        chunk -= z;
        pos += z;
      }
      continue;
    }
    if (pos < sig_off && pos + chunk > sig_off) {
      chunk = sig_off - pos;
    }
    atto_sha256_update(&ctx, p + pos, chunk);
    pos += chunk;
  }
  atto_sha256_final(&ctx, out);
}
