/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/errno.h>
#include <atto/iso9660.h>
#include <atto/string.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

uint16_t iso9660_rd_le16(const uint8_t *p) {
  return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

uint16_t iso9660_rd_be16(const uint8_t *p) {
  return (uint16_t)p[1] | ((uint16_t)p[0] << 8);
}

uint32_t iso9660_rd_le32(const uint8_t *p) {
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
         ((uint32_t)p[3] << 24);
}

uint32_t iso9660_rd_be32(const uint8_t *p) {
  return (uint32_t)p[3] | ((uint32_t)p[2] << 8) | ((uint32_t)p[1] << 16) |
         ((uint32_t)p[0] << 24);
}

uint32_t iso9660_rd_u32_both(const uint8_t *p) {
  uint32_t le = iso9660_rd_le32(p);
  uint32_t be = iso9660_rd_be32(p + 4);

  if (le == be)
    return le;
  /* Be tolerant for malformed-but-sane images: prefer non-zero matching form.
   */
  if (le != 0)
    return le;
  return be;
}

uint16_t iso9660_rd_u16_both(const uint8_t *p) {
  uint16_t le = iso9660_rd_le16(p);
  uint16_t be = iso9660_rd_be16(p + 2);

  if (le == be)
    return le;
  if (le != 0)
    return le;
  return be;
}

bool iso9660_name_is_dot(const struct iso9660_dir_record *rec) {
  return rec->file_id_len == 1 &&
         (rec->name[0] == '\0' || rec->name[0] == '\1');
}

static void iso9660_normalize_plain_name(char *name, size_t *len, bool lower) {
  size_t i;
  size_t n = *len;

  /* Strip version suffix ;N */
  for (i = 0; i < n; i++) {
    if (name[i] == ';') {
      n = i;
      break;
    }
  }
  /* Strip trailing dot */
  if (n > 0 && name[n - 1] == '.')
    n--;

  for (i = 0; i < n; i++) {
    if (lower && name[i] >= 'A' && name[i] <= 'Z')
      name[i] = (char)(name[i] - 'A' + 'a');
  }

  name[n] = '\0';
  *len = n;
}

static size_t iso9660_decode_joliet_name(const uint8_t *src, size_t src_len,
                                         char *dst, size_t dst_size) {
  size_t i;
  size_t out = 0;

  if (dst_size == 0)
    return 0;

  for (i = 0; i + 1 < src_len && out + 1 < dst_size; i += 2) {
    uint16_t ch = (uint16_t)((uint16_t)src[i] << 8) | (uint16_t)src[i + 1];

    if (ch == 0)
      break;
    if (ch == ';')
      break;
    if (ch == '.' && (i + 2 >= src_len)) {
      /* trailing dot from some Joliet producers */
      break;
    }
    if (ch < 0x80U && ch >= 0x20U)
      dst[out++] = (char)ch;
    else
      dst[out++] = '?';
  }

  /* Trim trailing dot */
  while (out > 0 && dst[out - 1] == '.')
    out--;
  dst[out] = '\0';
  return out;
}

static bool iso9660_rr_sig(const uint8_t *p, char a, char b) {
  return p[0] == (uint8_t)a && p[1] == (uint8_t)b;
}

static void iso9660_parse_susp(struct iso9660_dir_record *out,
                               const uint8_t *su, size_t su_len) {
  size_t off = 0;
  char nm[256];
  size_t nm_len = 0;
  bool nm_seen = false;
  bool nm_continue = false;

  while (off + 4 <= su_len) {
    uint8_t len = su[off + 2];
    uint8_t ver = su[off + 3];
    const uint8_t *p = su + off;

    if (len < 4 || off + len > su_len)
      break;

    if (iso9660_rr_sig(p, 'N', 'M') && ver == 1 && len >= 5) {
      uint8_t flags = p[4];
      size_t n = (size_t)len - 5;

      if ((flags & 0x02U) != 0) {
        /* CURRENT "." */
        if (nm_len + 1 < sizeof(nm)) {
          nm[nm_len++] = '.';
          nm[nm_len] = '\0';
        }
        nm_seen = true;
        nm_continue = false;
      } else if ((flags & 0x04U) != 0) {
        /* PARENT ".." */
        if (nm_len + 2 < sizeof(nm)) {
          nm[nm_len++] = '.';
          nm[nm_len++] = '.';
          nm[nm_len] = '\0';
        }
        nm_seen = true;
        nm_continue = false;
      } else {
        if (!nm_continue)
          nm_len = 0;
        if (nm_len + n >= sizeof(nm))
          n = sizeof(nm) - 1 - nm_len;
        memcpy(nm + nm_len, p + 5, n);
        nm_len += n;
        nm[nm_len] = '\0';
        nm_seen = true;
        nm_continue = (flags & 0x01U) != 0;
      }
    } else if (iso9660_rr_sig(p, 'P', 'X') && ver == 1 && len >= 36) {
      out->mode = iso9660_rd_u32_both(p + 4) & 07777U;
      /* Skip links at 12, uid at 20, gid at 28 */
      out->uid = iso9660_rd_u32_both(p + 20);
      out->gid = iso9660_rd_u32_both(p + 28);
      out->has_mode = true;
    } else if (iso9660_rr_sig(p, 'S', 'L') && ver == 1) {
      /* Parse to validate presence; VFS has no symlink type. */
      (void)p;
    } else if (iso9660_rr_sig(p, 'C', 'E') && ver == 1 && len >= 28) {
      /* Continuation area not supported in this minimal driver. */
      break;
    } else if (iso9660_rr_sig(p, 'S', 'T') && ver == 1) {
      break;
    }

    off += len;
  }

  if (nm_seen && nm_len > 0) {
    size_t copy = nm_len;

    if (copy >= sizeof(out->name))
      copy = sizeof(out->name) - 1;
    memcpy(out->name, nm, copy);
    out->name[copy] = '\0';
    out->name_len = (uint8_t)copy;
    out->has_name = true;
  }
}

int iso9660_parse_pvd(const uint8_t *sector, struct iso9660_pvd *out) {
  uint32_t block_size;
  uint32_t root_len;
  uint32_t root_ext;
  uint32_t space_size;

  if (sector == NULL || out == NULL)
    return -EINVAL;
  if (sector[0] != 1)
    return -EINVAL;
  if (memcmp(sector + 1, "CD001", 5) != 0)
    return -EINVAL;
  if (sector[6] != 1)
    return -EINVAL;

  block_size = iso9660_rd_u16_both(sector + 128);
  space_size = iso9660_rd_u32_both(sector + 80);
  root_ext = iso9660_rd_u32_both(sector + 156 + 2);
  root_len = iso9660_rd_u32_both(sector + 156 + 10);

  if (block_size != 512 && block_size != 1024 && block_size != 2048 &&
      block_size != 4096)
    return -EINVAL;
  if (space_size == 0)
    return -EINVAL;
  if (root_len == 0)
    return -EINVAL;

  memset(out, 0, sizeof(*out));
  out->logical_block_size = block_size;
  out->path_table_size = iso9660_rd_u32_both(sector + 132);
  out->path_table_lba_le = iso9660_rd_le32(sector + 140);
  out->path_table_lba_be = iso9660_rd_be32(sector + 148);
  out->root_extent_lba = root_ext;
  out->root_data_len = root_len;
  out->volume_space_size = space_size;
  /* Bit 0 of file flags is "existence hidden" in ISO9660; not a lowercase
   * flag. We keep the field for diagnostics and treat plain names as
   * case-insensitive by lowercasing A-Z. */
  out->name_flags = 0;
  return 0;
}

int iso9660_parse_dir_record(const uint8_t *buf, size_t size, size_t offset,
                             struct iso9660_dir_record *out, size_t *record_len,
                             bool joliet) {
  const uint8_t *p;
  uint8_t len;
  uint8_t fi_len;
  size_t su_off;
  size_t su_len;
  size_t name_len;

  if (buf == NULL || out == NULL || record_len == NULL)
    return -EINVAL;
  if (offset >= size)
    return -ENOENT;

  p = buf + offset;
  len = p[0];
  if (len == 0) {
    *record_len = 0;
    return -EAGAIN;
  }
  if (len < 33 || offset + len > size)
    return -EINVAL;

  fi_len = p[32];
  if ((size_t)33 + fi_len > len)
    return -EINVAL;

  memset(out, 0, sizeof(*out));
  out->extent_lba = iso9660_rd_u32_both(p + 2);
  out->data_len = iso9660_rd_u32_both(p + 10);
  out->flags = p[25];
  out->file_id_len = fi_len;
  out->mode = (out->flags & 0x02U) ? 0555U : 0444U;
  out->uid = 0;
  out->gid = 0;

  if (fi_len == 1 && (p[33] == 0 || p[33] == 1)) {
    out->name[0] = (p[33] == 0) ? '.' : '.';
    if (p[33] == 1) {
      out->name[1] = '.';
      out->name[2] = '\0';
      out->name_len = 2;
    } else {
      out->name[1] = '\0';
      out->name_len = 1;
    }
  } else if (joliet) {
    name_len = iso9660_decode_joliet_name(p + 33, fi_len, out->name,
                                          sizeof(out->name));
    out->name_len = (uint8_t)name_len;
  } else {
    size_t n = fi_len;

    if (n >= sizeof(out->name))
      n = sizeof(out->name) - 1;
    memcpy(out->name, p + 33, n);
    out->name[n] = '\0';
    name_len = n;
    iso9660_normalize_plain_name(out->name, &name_len, true);
    out->name_len = (uint8_t)name_len;
  }

  su_off = 33 + fi_len;
  if ((fi_len % 2U) == 0)
    su_off++;
  if (su_off < len) {
    su_len = (size_t)len - su_off;
    iso9660_parse_susp(out, p + su_off, su_len);
  }

  *record_len = len;
  return 0;
}
