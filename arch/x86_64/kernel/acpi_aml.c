/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/acpi_aml.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

static void aml_memset(void *dst, int c, size_t n) {
  uint8_t *d = (uint8_t *)dst;
  size_t i;

  for (i = 0; i < n; i++)
    d[i] = (uint8_t)c;
}

static void aml_copy(char *dst, size_t dst_len, const char *src) {
  size_t i = 0;

  if (dst == NULL || dst_len == 0)
    return;
  if (src == NULL) {
    dst[0] = '\0';
    return;
  }
  while (src[i] != '\0' && i + 1 < dst_len) {
    dst[i] = src[i];
    i++;
  }
  dst[i] = '\0';
}

static bool aml_streq(const char *a, const char *b) {
  size_t i = 0;

  if (a == NULL || b == NULL)
    return false;
  while (a[i] != '\0' && b[i] != '\0') {
    if (a[i] != b[i])
      return false;
    i++;
  }
  return a[i] == b[i];
}

static bool aml_is_name_char(uint8_t c) {
  return (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
}

static size_t aml_parse_pkg_length(const uint8_t *buf, size_t len, size_t off,
                                   uint32_t *pkg_len, size_t *pkg_len_bytes) {
  uint8_t b0;
  uint8_t follow;
  uint32_t value;
  size_t i;

  if (buf == NULL || pkg_len == NULL || pkg_len_bytes == NULL || off >= len)
    return 0;
  b0 = buf[off];
  follow = (uint8_t)((b0 >> 6) & 0x3U);
  if (off + 1U + follow > len)
    return 0;
  if (follow == 0) {
    value = b0 & 0x3fU;
  } else {
    value = (uint32_t)(b0 & 0x0fU);
    for (i = 0; i < follow; i++)
      value |= (uint32_t)buf[off + 1U + i] << (4U + 8U * i);
  }
  *pkg_len = value;
  *pkg_len_bytes = (size_t)follow + 1U;
  if (value < *pkg_len_bytes)
    return 0;
  return 1;
}

static size_t aml_parse_name_seg(const uint8_t *buf, size_t len, size_t off,
                                 char out[5]) {
  size_t i;

  if (out == NULL || off + 4 > len)
    return 0;
  for (i = 0; i < 4; i++) {
    if (!aml_is_name_char(buf[off + i]))
      return 0;
    out[i] = (char)buf[off + i];
  }
  out[4] = '\0';
  return 4;
}

static size_t aml_parse_name_string(const uint8_t *buf, size_t len, size_t off,
                                    char *out, size_t out_len) {
  size_t i = off;
  size_t pos = 0;
  uint8_t count;
  size_t s;

  if (buf == NULL || out == NULL || out_len == 0 || i >= len)
    return 0;
  out[0] = '\0';

  if (buf[i] == '\\') {
    if (pos + 2 > out_len)
      return 0;
    out[pos++] = '\\';
    out[pos] = '\0';
    i++;
  } else {
    while (i < len && buf[i] == '^') {
      if (pos + 2 > out_len)
        return 0;
      out[pos++] = '^';
      out[pos] = '\0';
      i++;
    }
  }

  if (i >= len)
    return 0;
  if (buf[i] == 0x00U) {
    if (pos == 0) {
      out[0] = '\\';
      out[1] = '\0';
    }
    return (i + 1) - off;
  }
  if (buf[i] == 0x2eU) {
    i++;
    count = 2;
  } else if (buf[i] == 0x2fU) {
    i++;
    if (i >= len)
      return 0;
    count = buf[i++];
  } else {
    count = 1;
  }

  for (s = 0; s < count; s++) {
    char seg[5];
    size_t n = aml_parse_name_seg(buf, len, i, seg);
    size_t j;

    if (n == 0)
      return 0;
    if (s != 0) {
      if (pos + 2 > out_len)
        return 0;
      out[pos++] = '.';
    }
    for (j = 0; j < 4; j++) {
      if (pos + 2 > out_len)
        return 0;
      out[pos++] = seg[j];
    }
    out[pos] = '\0';
    i += n;
  }
  return i - off;
}

static void aml_join_path(char *out, size_t out_len, const char *scope,
                          const char *name) {
  size_t pos = 0;
  size_t i = 0;
  const char *p = name;

  if (out == NULL || out_len == 0)
    return;
  out[0] = '\0';
  if (name == NULL)
    return;

  if (p[0] == '\\') {
    out[pos++] = '\\';
    out[pos] = '\0';
    p++;
  } else {
    if (scope != NULL && scope[0] != '\0') {
      while (scope[i] != '\0' && pos + 1 < out_len)
        out[pos++] = scope[i++];
      out[pos] = '\0';
    } else {
      out[pos++] = '\\';
      out[pos] = '\0';
    }
  }

  while (*p == '^') {
    if (pos > 1) {
      while (pos > 0 && out[pos - 1] != '.' && out[pos - 1] != '\\')
        pos--;
      if (pos > 0 && out[pos - 1] == '.')
        pos--;
      if (pos == 0)
        pos = 1;
      out[pos] = '\0';
    }
    p++;
  }

  if (*p == '\0')
    return;
  if (pos > 0 && out[pos - 1] != '\\' && pos + 1 < out_len) {
    out[pos++] = '.';
    out[pos] = '\0';
  }
  while (*p != '\0' && pos + 1 < out_len)
    out[pos++] = *p++;
  out[pos] = '\0';
}

static bool aml_last_seg(const char *path, char seg[5]) {
  const char *p = path;
  const char *last = NULL;
  size_t i = 0;

  if (path == NULL || seg == NULL)
    return false;
  while (*p != '\0') {
    last = p;
    while (*p != '\0' && *p != '.')
      p++;
    if (*p == '.')
      p++;
  }
  if (last == NULL)
    return false;
  while (last[i] != '\0' && last[i] != '.' && i < 4) {
    seg[i] = last[i];
    i++;
  }
  while (i < 4)
    seg[i++] = '_';
  seg[4] = '\0';
  return true;
}

static bool aml_parse_integer(const uint8_t *buf, size_t len, size_t *off,
                              uint64_t *value) {
  uint8_t op;
  size_t n = 0;

  if (buf == NULL || off == NULL || value == NULL || *off >= len)
    return false;
  op = buf[*off];
  if (op == 0x00U) {
    *value = 0;
    n = 1;
  } else if (op == 0x01U) {
    *value = 1;
    n = 1;
  } else if (op == 0xffU) {
    *value = 0xffffffffffffffffULL;
    n = 1;
  } else if (op == 0x0aU) {
    if (*off + 2 > len)
      return false;
    *value = buf[*off + 1];
    n = 2;
  } else if (op == 0x0bU) {
    if (*off + 3 > len)
      return false;
    *value = (uint64_t)buf[*off + 1] | ((uint64_t)buf[*off + 2] << 8);
    n = 3;
  } else if (op == 0x0cU) {
    uint32_t v = 0;
    size_t i;

    if (*off + 5 > len)
      return false;
    for (i = 0; i < 4; i++)
      v |= (uint32_t)buf[*off + 1 + i] << (8U * i);
    *value = v;
    n = 5;
  } else if (op == 0x0eU) {
    uint64_t v = 0;
    size_t i;

    if (*off + 9 > len)
      return false;
    for (i = 0; i < 8; i++)
      v |= (uint64_t)buf[*off + 1 + i] << (8U * i);
    *value = v;
    n = 9;
  } else {
    return false;
  }
  *off += n;
  return true;
}

static void aml_eisaid_to_string(uint32_t id, char out[8]) {
  static const char hex[] = "0123456789ABCDEF";
  uint8_t b0 = (uint8_t)(id & 0xffU);
  uint8_t b1 = (uint8_t)((id >> 8) & 0xffU);
  uint8_t b2 = (uint8_t)((id >> 16) & 0xffU);
  uint8_t b3 = (uint8_t)((id >> 24) & 0xffU);
  char c1 = (char)('@' + ((b0 >> 2) & 0x1fU));
  char c2 = (char)('@' + (((b0 & 0x3U) << 3) | ((b1 >> 5) & 0x7U)));
  char c3 = (char)('@' + (b1 & 0x1fU));

  out[0] = c1;
  out[1] = c2;
  out[2] = c3;
  out[3] = hex[(b2 >> 4) & 0xfU];
  out[4] = hex[b2 & 0xfU];
  out[5] = hex[(b3 >> 4) & 0xfU];
  out[6] = hex[b3 & 0xfU];
  out[7] = '\0';
}

static uint16_t aml_rd_le16(const uint8_t *p) {
  return (uint16_t)((uint16_t)p[0] | (uint16_t)((uint16_t)p[1] << 8U));
}

static uint32_t aml_rd_le32(const uint8_t *p) {
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8U) | ((uint32_t)p[2] << 16U) |
         ((uint32_t)p[3] << 24U);
}

bool acpi_aml_decode_crs(const uint8_t *buf, size_t len,
                         struct acpi_aml_crs *out) {
  size_t i = 0;

  if (out == NULL)
    return false;
  aml_memset(out, 0, sizeof(*out));
  if (buf == NULL || len == 0)
    return false;

  while (i < len) {
    uint8_t tag = buf[i];

    if (tag == 0x79U) {
      /* End tag: 0x79 + checksum byte. */
      if (i + 2 > len)
        return false;
      return true;
    }

    if ((tag & 0x80U) == 0U) {
      /* Small resource: type in bits 6:3, length in bits 2:0. */
      size_t dlen = (size_t)(tag & 0x7U);

      if (i + 1 + dlen > len)
        return false;
      /* Small IRQ descriptor type 0x4 (tag 0x22/0x23). */
      if ((((uint32_t)tag >> 3) & 0xfU) == 0x4U && dlen >= 2U &&
          !out->has_irq) {
        uint16_t mask = aml_rd_le16(buf + i + 1);

        for (uint32_t bit = 0; bit < 16U; bit++) {
          if ((mask & (uint16_t)(1U << bit)) != 0U) {
            out->irq = bit;
            out->has_irq = true;
            break;
          }
        }
      }
      i += 1 + dlen;
      continue;
    }

    /* Large resource: tag + 2-byte length. */
    {
      size_t dlen;
      size_t hdr;

      if (i + 3 > len)
        return false;
      dlen = (size_t)aml_rd_le16(buf + i + 1);
      hdr = i + 3;
      if (hdr + dlen > len)
        return false;

      if (tag == 0x86U && dlen >= 9U) {
        /* Memory32Fixed: ReadWrite(1) + base(4) + length(4). */
        out->mem32_base = aml_rd_le32(buf + hdr + 1);
        out->mem32_len = aml_rd_le32(buf + hdr + 5);
        out->has_mem32 = true;
      } else if (tag == 0x89U && dlen >= 6U) {
        /*
         * Extended Interrupt Descriptor:
         * flags(1), count(1), ints[count](4 each), optional vendor data.
         */
        uint8_t count = buf[hdr + 1];

        if (count > 0U && 2U + (size_t)count * 4U <= dlen) {
          out->irq = aml_rd_le32(buf + hdr + 2);
          out->has_irq = true;
        }
      } else if ((tag == 0x8cU || tag == 0x8dU) && dlen >= 22U) {
        /*
         * GpioInt/GpioIo (ACPI 5+), rev 2 layout:
         * rev(1), type(1), general_flags(2), int/io_flags(2),
         * pin_config(1), drive(2), debounce(2), pin_table_offset(2),
         * res_source_index(1), res_source_name_offset(2),
         * vendor_data_offset(2), vendor_data_length(2), then pin table.
         * Offsets are from descriptor data start (hdr).
         */
        uint16_t pin_off = aml_rd_le16(buf + hdr + 11);
        uint16_t src_name_off = aml_rd_le16(buf + hdr + 14);
        uint16_t vendor_off = aml_rd_le16(buf + hdr + 16);
        uint16_t pin_end = src_name_off;

        if (pin_end == 0U || pin_end > dlen)
          pin_end = vendor_off;
        if (pin_end == 0U || pin_end > dlen)
          pin_end = (uint16_t)dlen;
        if ((size_t)pin_off + 2U <= pin_end && (size_t)pin_off + 2U <= dlen) {
          uint16_t pin = aml_rd_le16(buf + hdr + (size_t)pin_off);

          if (tag == 0x8cU) {
            out->gpio_int_pin = pin;
            out->gpio_int_flags = buf[hdr + 4];
            out->has_gpio_int = true;
          } else {
            out->gpio_io_pin = pin;
            out->has_gpio_io = true;
          }
        }
      } else if (tag == 0x8eU && dlen >= 12U) {
        /*
         * I2C Serial Bus (ACPI 5+), common layout:
         * rev(1), rs_index(1), type(1), flags(1),
         * type_flags(2), type_rev(1), type_data_len(2),
         * slave_address(2), connection_speed(4), ...
         * Offsets below are from descriptor data start (hdr).
         */
        size_t addr_off = 9U;
        size_t speed_off = 11U;

        if (speed_off + 4U <= dlen) {
          out->i2c_address = aml_rd_le16(buf + hdr + addr_off);
          out->i2c_speed = aml_rd_le32(buf + hdr + speed_off);
          out->i2c_addr_mode = (uint8_t)(buf[hdr + 3] & 0x1U);
          out->has_i2c = true;
        }
      }

      i = hdr + dlen;
    }
  }

  /* No end tag seen, but buffer ended cleanly. */
  return true;
}
static void aml_u64_to_hex(char *out, size_t out_len, uint64_t value) {
  static const char hex[] = "0123456789ABCDEF";
  char tmp[19];
  size_t i = 0;
  size_t j = 0;

  if (out == NULL || out_len == 0)
    return;
  if (value == 0) {
    aml_copy(out, out_len, "0x0");
    return;
  }
  while (value != 0 && i < 16) {
    tmp[i++] = hex[value & 0xfU];
    value >>= 4;
  }
  if (out_len < i + 3) {
    out[0] = '\0';
    return;
  }
  out[j++] = '0';
  out[j++] = 'x';
  while (i > 0)
    out[j++] = tmp[--i];
  out[j] = '\0';
}

struct aml_device_state {
  char path[96];
  char hid[16];
  char cid[16];
  char cids[ACPI_AML_MAX_CIDS][16];
  uint8_t cid_count;
  char uid[16];
  uint64_t adr;
  uint64_t sta;
  bool has_adr;
  bool has_sta;
  bool crs_static;
  bool crs_method;
  bool hid_method;
  bool cid_method;
  bool uid_method;
  bool adr_method;
  bool sta_method;
  uint8_t crs_data[ACPI_AML_CRS_MAX];
  uint8_t crs_len;
  struct acpi_aml_crs crs_res;
  bool has_crs_res;
};

static void aml_device_init(struct aml_device_state *dev, const char *path) {
  if (dev == NULL)
    return;
  aml_memset(dev, 0, sizeof(*dev));
  aml_copy(dev->path, sizeof(dev->path), path);
}

static void aml_emit_device(acpi_aml_device_cb cb, void *ctx,
                            const struct aml_device_state *dev) {
  struct acpi_aml_device_info info;
  uint8_t i;

  if (cb == NULL || dev == NULL)
    return;
  aml_memset(&info, 0, sizeof(info));
  aml_copy(info.path, sizeof(info.path), dev->path);
  aml_copy(info.hid, sizeof(info.hid), dev->hid);
  aml_copy(info.cid, sizeof(info.cid), dev->cid);
  info.cid_count = dev->cid_count;
  for (i = 0; i < dev->cid_count && i < ACPI_AML_MAX_CIDS; i++)
    aml_copy(info.cids[i], sizeof(info.cids[i]), dev->cids[i]);
  aml_copy(info.uid, sizeof(info.uid), dev->uid);
  info.adr = dev->adr;
  info.sta = dev->sta;
  info.has_adr = dev->has_adr;
  info.has_sta = dev->has_sta;
  info.hid_method = dev->hid_method;
  info.cid_method = dev->cid_method;
  info.uid_method = dev->uid_method;
  info.adr_method = dev->adr_method;
  info.sta_method = dev->sta_method;
  info.crs_method = dev->crs_method;
  info.crs_static = dev->crs_static;
  info.crs_len = dev->crs_len;
  for (i = 0; i < dev->crs_len && i < ACPI_AML_CRS_MAX; i++)
    info.crs_data[i] = dev->crs_data[i];
  if (dev->crs_method)
    info.crs = "method";
  else if (dev->crs_static)
    info.crs = "static";
  else
    info.crs = "none";
  info.crs_res = dev->crs_res;
  cb(ctx, &info);
}

static bool aml_parse_package_ids(const uint8_t *buf, size_t len, size_t op_off,
                                  char ids[][16], size_t ids_cap,
                                  uint8_t *id_count) {
  uint32_t pkg_len = 0;
  size_t pkg_len_bytes = 0;
  size_t obj_end;
  size_t i;
  uint8_t op;

  if (id_count != NULL)
    *id_count = 0;
  if (buf == NULL || ids == NULL || op_off >= len)
    return false;
  op = buf[op_off];
  if (op != 0x12U && op != 0x13U)
    return false;
  if (!aml_parse_pkg_length(buf, len, op_off + 1, &pkg_len, &pkg_len_bytes))
    return false;
  obj_end = op_off + 1 + pkg_len;
  if (obj_end > len)
    return false;
  i = op_off + 1 + pkg_len_bytes;
  if (op == 0x12U) {
    if (i >= obj_end)
      return false;
    i++; /* NumElements */
  } else {
    uint64_t count = 0;
    if (!aml_parse_integer(buf, obj_end, &i, &count))
      return true; /* unknown var-count encoding; caller skips by PkgLength */
  }

  while (i < obj_end) {
    uint64_t v = 0;
    size_t next = i;

    if (buf[i] == 0x0dU) {
      size_t j = i + 1;
      size_t n = 0;
      char tmp[16];

      while (j < obj_end && buf[j] != '\0')
        j++;
      if (j >= obj_end)
        break;
      while ((i + 1 + n) < j && n + 1 < sizeof(tmp)) {
        tmp[n] = (char)buf[i + 1 + n];
        n++;
      }
      tmp[n] = '\0';
      if (id_count != NULL && *id_count < ids_cap) {
        aml_copy(ids[*id_count], 16, tmp);
        (*id_count)++;
      }
      i = j + 1;
      continue;
    }
    if (aml_parse_integer(buf, obj_end, &next, &v)) {
      if (id_count != NULL && *id_count < ids_cap) {
        aml_eisaid_to_string((uint32_t)v, ids[*id_count]);
        (*id_count)++;
      }
      i = next;
      continue;
    }
    if (buf[i] == 0x12U || buf[i] == 0x13U || buf[i] == 0x11U) {
      uint32_t elen = 0;
      size_t elb = 0;

      if (!aml_parse_pkg_length(buf, obj_end, i + 1, &elen, &elb))
        break;
      if (i + 1 + elen > obj_end || i + 1 + elen <= i)
        break;
      /* Nested package/buffer element: skip by its own length. */
      i = i + 1 + elen;
      continue;
    }
    if (buf[i] == '\\' || buf[i] == '^' || buf[i] == 0x2eU || buf[i] == 0x2fU ||
        aml_is_name_char(buf[i])) {
      char name[64];
      size_t n = aml_parse_name_string(buf, obj_end, i, name, sizeof(name));

      if (n == 0)
        break;
      i += n;
      continue;
    }
    /* Unknown element type: caller skips to package end via PkgLength. */
    break;
  }

  return true;
}

static bool aml_parse_name_data(const uint8_t *buf, size_t len, size_t *off,
                                bool *is_buffer, uint64_t *int_value,
                                bool *is_int, char *str_value, size_t str_len,
                                const uint8_t **buf_data,
                                size_t *buf_data_len) {
  uint8_t op;
  uint64_t v;

  if (is_buffer)
    *is_buffer = false;
  if (is_int)
    *is_int = false;
  if (int_value)
    *int_value = 0;
  if (str_value != NULL && str_len > 0)
    str_value[0] = '\0';
  if (buf_data)
    *buf_data = NULL;
  if (buf_data_len)
    *buf_data_len = 0;
  if (buf == NULL || off == NULL || *off >= len)
    return false;
  op = buf[*off];

  if (op == 0x0dU) {
    size_t i = *off + 1;
    size_t n = 0;

    while (i < len && buf[i] != '\0')
      i++;
    if (i >= len)
      return false;
    if (str_value != NULL && str_len > 0) {
      while ((*off + 1 + n) < i && n + 1 < str_len) {
        str_value[n] = (char)buf[*off + 1 + n];
        n++;
      }
      str_value[n] = '\0';
    }
    *off = i + 1;
    return true;
  }

  if (op == 0x11U || op == 0x12U || op == 0x13U) {
    uint32_t pkg_len = 0;
    size_t pkg_len_bytes = 0;
    size_t start = *off;
    size_t inner;
    uint64_t buf_size = 0;

    if (!aml_parse_pkg_length(buf, len, start + 1, &pkg_len, &pkg_len_bytes))
      return false;
    if (start + 1 + pkg_len > len)
      return false;
    if (op == 0x11U) {
      inner = start + 1 + pkg_len_bytes;
      if (inner > start + 1 + pkg_len)
        return false;
      if (!aml_parse_integer(buf, start + 1 + pkg_len, &inner, &buf_size)) {
        if (is_buffer)
          *is_buffer = true;
        *off = start + 1 + pkg_len;
        return true;
      }
      if (inner + (size_t)buf_size > start + 1 + pkg_len)
        return false;
      if (is_buffer)
        *is_buffer = true;
      if (buf_data)
        *buf_data = buf + inner;
      if (buf_data_len)
        *buf_data_len = (size_t)buf_size;
    }
    /* Package/VarPackage/Buffer: skip whole object by PkgLength. */
    *off = start + 1 + pkg_len;
    return true;
  }

  if (aml_parse_integer(buf, len, off, &v)) {
    if (is_int)
      *is_int = true;
    if (int_value)
      *int_value = v;
    return true;
  }

  return false;
}

static void aml_apply_name(struct aml_device_state *dev, const char *seg,
                           bool is_buffer, uint64_t int_value, bool is_int,
                           const char *str_value, const uint8_t *buf_data,
                           size_t buf_data_len) {
  if (dev == NULL || seg == NULL)
    return;

  if (aml_streq(seg, "_HID")) {
    if (str_value != NULL && str_value[0] != '\0')
      aml_copy(dev->hid, sizeof(dev->hid), str_value);
    else if (is_int)
      aml_eisaid_to_string((uint32_t)int_value, dev->hid);
  } else if (aml_streq(seg, "_CID")) {
    if (str_value != NULL && str_value[0] != '\0')
      aml_copy(dev->cid, sizeof(dev->cid), str_value);
    else if (is_int)
      aml_eisaid_to_string((uint32_t)int_value, dev->cid);
  } else if (aml_streq(seg, "_UID")) {
    if (str_value != NULL && str_value[0] != '\0')
      aml_copy(dev->uid, sizeof(dev->uid), str_value);
    else if (is_int)
      aml_u64_to_hex(dev->uid, sizeof(dev->uid), int_value);
  } else if (aml_streq(seg, "_ADR")) {
    if (is_int) {
      dev->adr = int_value;
      dev->has_adr = true;
    }
  } else if (aml_streq(seg, "_STA")) {
    if (is_int) {
      dev->sta = int_value;
      dev->has_sta = true;
    }
  } else if (aml_streq(seg, "_CRS")) {
    if (is_buffer) {
      dev->crs_static = true;
      dev->has_crs_res =
          acpi_aml_decode_crs(buf_data, buf_data_len, &dev->crs_res);
    }
  }
}

static void aml_set_error(const uint8_t *buf, size_t len, size_t off,
                          struct acpi_aml_walk_stats *stats) {
  size_t i;

  if (stats == NULL)
    return;
  stats->error_offset = off;
  stats->error_bytes_len = 0;
  if (buf == NULL)
    return;
  for (i = 0; i < 8 && (off + i) < len; i++) {
    stats->error_bytes[i] = buf[off + i];
    stats->error_bytes_len++;
  }
}

static bool aml_skip_term_arg(const uint8_t *buf, size_t len, size_t *off) {
  uint8_t op;
  uint64_t v;
  char name[64];
  size_t n;

  if (buf == NULL || off == NULL || *off >= len)
    return false;
  op = buf[*off];

  if (op == 0x00U || op == 0x01U || op == 0x0aU || op == 0x0bU || op == 0x0cU ||
      op == 0x0eU || op == 0xffU) {
    return aml_parse_integer(buf, len, off, &v);
  }

  if (op == 0x0dU) {
    size_t i = *off + 1;

    while (i < len && buf[i] != 0x00U)
      i++;
    if (i >= len)
      return false;
    *off = i + 1;
    return true;
  }

  if (op == 0x11U || op == 0x12U || op == 0x13U) {
    uint32_t pkg_len = 0;
    size_t pkg_len_bytes = 0;

    if (!aml_parse_pkg_length(buf, len, *off + 1, &pkg_len, &pkg_len_bytes))
      return false;
    if (*off + 1 + pkg_len > len)
      return false;
    *off = *off + 1 + pkg_len;
    return true;
  }

  if (op == 0x5bU) {
    /* Buffer-like or other ext not expected as TermArg here. */
    return false;
  }

  if (op == '\\' || op == '^' || op == 0x2eU || op == 0x2fU ||
      aml_is_name_char(op)) {
    n = aml_parse_name_string(buf, len, *off, name, sizeof(name));
    if (n == 0)
      return false;
    *off += n;
    return true;
  }

  if (op >= 0x68U && op <= 0x6eU) {
    (*off)++;
    return true;
  }

  if (op >= 0x60U && op <= 0x67U) {
    (*off)++;
    return true;
  }

  return false;
}

static bool aml_walk_scope(const uint8_t *buf, size_t start, size_t end,
                           const char *scope_path, acpi_aml_device_cb cb,
                           void *ctx, struct acpi_aml_walk_stats *stats,
                           int depth, struct aml_device_state *dev_state) {
  size_t i = start;

  if (buf == NULL || stats == NULL || scope_path == NULL)
    return false;
  if (depth > 32) {
    aml_set_error(buf, end, start, stats);
    return false;
  }

  while (i < end) {
    uint8_t op = buf[i];

    if (op == 0x00U) {
      i++;
      continue;
    }

    if (op == 0x08U) {
      char name[64];
      char full[128];
      char seg[5];
      size_t name_len;
      size_t val_off;
      bool is_buffer = false;
      bool is_int = false;
      uint64_t int_value = 0;
      char str_value[16];

      name_len = aml_parse_name_string(buf, end, i + 1, name, sizeof(name));
      if (name_len == 0) {
        stats->skipped++;
        i++;
        continue;
      }
      aml_join_path(full, sizeof(full), scope_path, name);
      val_off = i + 1 + name_len;
      if (!aml_last_seg(full, seg)) {
        stats->skipped++;
        i++;
        continue;
      }

      if (dev_state != NULL &&
          (aml_streq(seg, "_HID") || aml_streq(seg, "_CID") ||
           aml_streq(seg, "_UID") || aml_streq(seg, "_ADR") ||
           aml_streq(seg, "_STA") || aml_streq(seg, "_CRS"))) {
        aml_memset(str_value, 0, sizeof(str_value));
        if (val_off < end && (buf[val_off] == 0x12U || buf[val_off] == 0x13U) &&
            (aml_streq(seg, "_CID") || aml_streq(seg, "_HID") ||
             aml_streq(seg, "_UID"))) {
          char ids[ACPI_AML_MAX_CIDS][16];
          uint8_t id_count = 0;
          uint8_t k;

          aml_memset(ids, 0, sizeof(ids));
          aml_parse_package_ids(buf, end, val_off, ids, ACPI_AML_MAX_CIDS,
                                &id_count);
          if (aml_streq(seg, "_CID")) {
            dev_state->cid_count = 0;
            for (k = 0; k < id_count && k < ACPI_AML_MAX_CIDS; k++) {
              aml_copy(dev_state->cids[k], sizeof(dev_state->cids[k]), ids[k]);
              dev_state->cid_count++;
            }
            if (id_count > 0)
              aml_copy(dev_state->cid, sizeof(dev_state->cid), ids[0]);
          } else if (id_count > 0) {
            aml_copy(str_value, sizeof(str_value), ids[0]);
          }
        }
        {
          const uint8_t *bdata = NULL;
          size_t bdata_len = 0;

          if (aml_parse_name_data(buf, end, &val_off, &is_buffer, &int_value,
                                  &is_int, str_value, sizeof(str_value), &bdata,
                                  &bdata_len)) {
            aml_apply_name(dev_state, seg, is_buffer, int_value, is_int,
                           str_value, bdata, bdata_len);
            if (aml_streq(seg, "_CRS") && is_buffer && bdata_len > 0) {
              size_t k;
              size_t copy = bdata_len;

              if (copy > ACPI_AML_CRS_MAX)
                copy = ACPI_AML_CRS_MAX;
              dev_state->crs_len = (uint8_t)copy;
              for (k = 0; k < copy; k++)
                dev_state->crs_data[k] = bdata[k];
            }
            stats->objects++;
            i = val_off;
            continue;
          }
        }
        aml_set_error(buf, end, i, stats);
        return false;
      }

      aml_memset(str_value, 0, sizeof(str_value));
      {
        const uint8_t *bdata = NULL;
        size_t bdata_len = 0;

        if (aml_parse_name_data(buf, end, &val_off, &is_buffer, &int_value,
                                &is_int, str_value, sizeof(str_value), &bdata,
                                &bdata_len)) {
          stats->objects++;
          i = val_off;
          continue;
        }
      }
      aml_set_error(buf, end, i, stats);
      return false;
    }

    if (op == 0x06U) {
      /* Alias (SourceName, AliasName) */
      char name[64];
      size_t n1;
      size_t n2;

      n1 = aml_parse_name_string(buf, end, i + 1, name, sizeof(name));
      if (n1 == 0) {
        aml_set_error(buf, end, i, stats);
        return false;
      }
      n2 = aml_parse_name_string(buf, end, i + 1 + n1, name, sizeof(name));
      if (n2 == 0) {
        aml_set_error(buf, end, i, stats);
        return false;
      }
      stats->objects++;
      i = i + 1 + n1 + n2;
      continue;
    }

    if (op == 0x15U) {
      /* External (NameString, ObjectType, ArgumentCount) */
      char name[64];
      size_t n;

      n = aml_parse_name_string(buf, end, i + 1, name, sizeof(name));
      if (n == 0 || i + 1 + n + 2 > end) {
        aml_set_error(buf, end, i, stats);
        return false;
      }
      stats->objects++;
      i = i + 1 + n + 2;
      continue;
    }

    if (op == 0x5bU) {
      uint8_t ext;
      size_t obj_end;

      if (i + 1 >= end) {
        aml_set_error(buf, end, i, stats);
        return false;
      }
      ext = buf[i + 1];

      if (ext == 0x01U) {
        /* Mutex: NameString SyncFlags */
        char name[64];
        size_t n = aml_parse_name_string(buf, end, i + 2, name, sizeof(name));

        if (n == 0 || i + 2 + n + 1 > end) {
          aml_set_error(buf, end, i, stats);
          return false;
        }
        stats->objects++;
        i = i + 2 + n + 1;
        continue;
      }

      if (ext == 0x80U) {
        /* OpRegion: NameString RegionSpace RegionOffset RegionLen */
        char name[64];
        size_t n;
        size_t j;

        n = aml_parse_name_string(buf, end, i + 2, name, sizeof(name));
        if (n == 0) {
          aml_set_error(buf, end, i, stats);
          return false;
        }
        j = i + 2 + n;
        if (j >= end) {
          aml_set_error(buf, end, i, stats);
          return false;
        }
        /* RegionSpace byte */
        j++;
        if (!aml_skip_term_arg(buf, end, &j)) {
          aml_set_error(buf, end, i, stats);
          return false;
        }
        if (!aml_skip_term_arg(buf, end, &j)) {
          aml_set_error(buf, end, i, stats);
          return false;
        }
        stats->objects++;
        stats->skipped++;
        i = j;
        continue;
      }

      if (ext == 0x88U) {
        /* DataTableRegion: NameString SignatureID OEMID OEMTableID */
        char name[64];
        size_t n;
        size_t j;

        n = aml_parse_name_string(buf, end, i + 2, name, sizeof(name));
        if (n == 0) {
          aml_set_error(buf, end, i, stats);
          return false;
        }
        j = i + 2 + n;
        if (!aml_skip_term_arg(buf, end, &j) ||
            !aml_skip_term_arg(buf, end, &j) ||
            !aml_skip_term_arg(buf, end, &j)) {
          aml_set_error(buf, end, i, stats);
          return false;
        }
        stats->objects++;
        stats->skipped++;
        i = j;
        continue;
      }

      if (ext == 0x81U || ext == 0x86U || ext == 0x87U) {
        /* Field/IndexField/BankField: PkgLength ... */
        uint32_t pkg_len = 0;
        size_t pkg_len_bytes = 0;

        if (!aml_parse_pkg_length(buf, end, i + 2, &pkg_len, &pkg_len_bytes)) {
          aml_set_error(buf, end, i, stats);
          return false;
        }
        obj_end = i + 2 + pkg_len;
        if (obj_end > end) {
          aml_set_error(buf, end, i, stats);
          return false;
        }
        stats->objects++;
        stats->skipped++;
        i = obj_end;
        continue;
      }

      if (ext == 0x13U) {
        /* CreateField: SourceBuff BitIndex NumBits NameString */
        char name[64];
        size_t n;
        size_t j = i + 2;

        if (!aml_skip_term_arg(buf, end, &j) ||
            !aml_skip_term_arg(buf, end, &j) ||
            !aml_skip_term_arg(buf, end, &j)) {
          aml_set_error(buf, end, i, stats);
          return false;
        }
        n = aml_parse_name_string(buf, end, j, name, sizeof(name));
        if (n == 0) {
          aml_set_error(buf, end, i, stats);
          return false;
        }
        stats->objects++;
        i = j + n;
        continue;
      }

      if (ext == 0x82U || ext == 0x83U || ext == 0x84U || ext == 0x85U) {
        char name[64];
        char full[128];
        size_t name_off;
        size_t name_len;
        uint32_t pkg_len = 0;
        size_t pkg_len_bytes = 0;

        if (!aml_parse_pkg_length(buf, end, i + 2, &pkg_len, &pkg_len_bytes)) {
          aml_set_error(buf, end, i, stats);
          return false;
        }
        obj_end = i + 2 + pkg_len;
        if (obj_end > end) {
          aml_set_error(buf, end, i, stats);
          return false;
        }
        name_off = i + 2 + pkg_len_bytes;
        name_len =
            aml_parse_name_string(buf, obj_end, name_off, name, sizeof(name));
        if (name_len == 0) {
          stats->skipped++;
          i = obj_end;
          continue;
        }
        aml_join_path(full, sizeof(full), scope_path, name);
        stats->objects++;

        if (ext == 0x82U) {
          struct aml_device_state dev;

          aml_device_init(&dev, full);
          if (!aml_walk_scope(buf, name_off + name_len, obj_end, full, cb, ctx,
                              stats, depth + 1, &dev))
            return false;
          aml_emit_device(cb, ctx, &dev);
          stats->devices++;
          i = obj_end;
          continue;
        }

        /* Processor/PowerRes/ThermalZone: named pkg, skip body. */
        stats->skipped++;
        i = obj_end;
        continue;
      }

      /* Unknown ext opcode with no known length. */
      aml_set_error(buf, end, i, stats);
      return false;
    }

    if (op == 0x10U) {
      uint32_t pkg_len = 0;
      size_t pkg_len_bytes = 0;
      size_t name_off;
      size_t obj_end;
      char name[64];
      char full[128];
      size_t name_len;

      if (!aml_parse_pkg_length(buf, end, i + 1, &pkg_len, &pkg_len_bytes)) {
        aml_set_error(buf, end, i, stats);
        return false;
      }
      obj_end = i + 1 + pkg_len;
      if (obj_end > end) {
        aml_set_error(buf, end, i, stats);
        return false;
      }
      name_off = i + 1 + pkg_len_bytes;
      name_len =
          aml_parse_name_string(buf, obj_end, name_off, name, sizeof(name));
      if (name_len == 0) {
        stats->skipped++;
        i = obj_end;
        continue;
      }
      aml_join_path(full, sizeof(full), scope_path, name);
      stats->objects++;
      stats->scopes++;
      if (!aml_walk_scope(buf, name_off + name_len, obj_end, full, cb, ctx,
                          stats, depth + 1, NULL))
        return false;
      i = obj_end;
      continue;
    }

    if (op == 0x14U) {
      uint32_t pkg_len = 0;
      size_t pkg_len_bytes = 0;
      size_t obj_end;
      char name[64];
      char full[128];
      size_t name_len;
      size_t name_off;
      char seg[5];

      if (!aml_parse_pkg_length(buf, end, i + 1, &pkg_len, &pkg_len_bytes)) {
        aml_set_error(buf, end, i, stats);
        return false;
      }
      obj_end = i + 1 + pkg_len;
      if (obj_end > end) {
        aml_set_error(buf, end, i, stats);
        return false;
      }
      name_off = i + 1 + pkg_len_bytes;
      name_len =
          aml_parse_name_string(buf, obj_end, name_off, name, sizeof(name));
      if (name_len != 0 && dev_state != NULL) {
        aml_join_path(full, sizeof(full), scope_path, name);
        if (aml_last_seg(full, seg)) {
          if (aml_streq(seg, "_CRS"))
            dev_state->crs_method = true;
          else if (aml_streq(seg, "_HID"))
            dev_state->hid_method = true;
          else if (aml_streq(seg, "_CID"))
            dev_state->cid_method = true;
          else if (aml_streq(seg, "_UID"))
            dev_state->uid_method = true;
          else if (aml_streq(seg, "_ADR"))
            dev_state->adr_method = true;
          else if (aml_streq(seg, "_STA"))
            dev_state->sta_method = true;
        }
      }
      stats->objects++;
      stats->methods++;
      i = obj_end;
      continue;
    }

    if (op == 0x8aU || op == 0x8bU || op == 0x8cU || op == 0x8dU ||
        op == 0x8fU) {
      /* CreateDWord/Word/Byte/Bit/QWordField: SourceBuff Index NameString */
      char name[64];
      size_t n;
      size_t j = i + 1;

      if (!aml_skip_term_arg(buf, end, &j) ||
          !aml_skip_term_arg(buf, end, &j)) {
        aml_set_error(buf, end, i, stats);
        return false;
      }
      n = aml_parse_name_string(buf, end, j, name, sizeof(name));
      if (n == 0) {
        aml_set_error(buf, end, i, stats);
        return false;
      }
      stats->objects++;
      i = j + n;
      continue;
    }

    /* Unknown opcode: cannot determine length safely. */
    aml_set_error(buf, end, i, stats);
    return false;
  }

  return true;
}

bool acpi_aml_walk(const uint8_t *aml, size_t len, acpi_aml_device_cb cb,
                   void *ctx, struct acpi_aml_walk_stats *stats) {
  struct acpi_aml_walk_stats local;

  if (stats == NULL)
    stats = &local;
  aml_memset(stats, 0, sizeof(*stats));
  if (aml == NULL || len == 0) {
    aml_set_error(aml, len, 0, stats);
    return false;
  }
  return aml_walk_scope(aml, 0, len, "\\", cb, ctx, stats, 0, NULL);
}
