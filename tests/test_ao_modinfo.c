/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/ao.h>
#include <atto/errno.h>
#include <atto/string.h>

#include "test.h"

static void wr16(uint8_t *p, uint16_t v) {
  p[0] = (uint8_t)v;
  p[1] = (uint8_t)(v >> 8);
}
static void wr32(uint8_t *p, uint32_t v) {
  p[0] = (uint8_t)v;
  p[1] = (uint8_t)(v >> 8);
  p[2] = (uint8_t)(v >> 16);
  p[3] = (uint8_t)(v >> 24);
}
static uint32_t rd_le32(const uint8_t *p) {
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
         ((uint32_t)p[3] << 24);
}

static size_t add_str(uint8_t *buf, size_t *off, const char *s) {
  size_t start = *off;
  size_t n = 0;

  while (s[n] != '\0') {
    buf[(*off)++] = (uint8_t)s[n++];
  }
  buf[(*off)++] = 0;
  return start;
}

static size_t build_valid_modinfo(uint8_t *buf, size_t cap) {
  /* Layout: header(92) + 1 dep(20) + 1 export(16) + strtab */
  size_t dep_off = 92;
  size_t export_off = dep_off + 20;
  size_t strtab_off = export_off + 16;
  size_t off = strtab_off;
  size_t name_off, ver_off, lic_off, build_off, init_off, exit_off;
  size_t dep_name_off, exp_name_off, exp_tag_off;
  uint32_t crc;

  memset(buf, 0, cap);
  buf[off++] = 0; /* strtab starts with NUL */
  name_off = add_str(buf, &off, "hello");
  ver_off = add_str(buf, &off, "1.2.3");
  lic_off = add_str(buf, &off, "MPL-2.0");
  build_off = add_str(buf, &off, "build123");
  init_off = add_str(buf, &off, "atto_module_init");
  exit_off = add_str(buf, &off, "atto_module_exit");
  dep_name_off = add_str(buf, &off, "core");
  exp_name_off = add_str(buf, &off, "hello_ping");
  exp_tag_off = add_str(buf, &off, "atto-1");

  wr32(buf + 0, ATTO_MODINFO_MAGIC);
  wr16(buf + 4, ATTO_MODINFO_VERSION);
  wr16(buf + 6, (uint16_t)sizeof(struct atto_modinfo_header));
  wr32(buf + 8, ATTO_MODINFO_ABI_VERSION);
  wr32(buf + 12, 1);
  wr32(buf + 16, 2);
  wr32(buf + 20, 3);
  wr32(buf + 24, 0);
  wr32(buf + 28, (uint32_t)name_off);
  wr32(buf + 32, (uint32_t)ver_off);
  wr32(buf + 36, (uint32_t)lic_off);
  wr32(buf + 40, 0);
  wr32(buf + 44, 0);
  wr32(buf + 48, (uint32_t)build_off);
  wr32(buf + 52, 1);
  wr32(buf + 56, (uint32_t)dep_off);
  wr32(buf + 60, 1);
  wr32(buf + 64, (uint32_t)export_off);
  wr32(buf + 68, (uint32_t)init_off);
  wr32(buf + 72, (uint32_t)exit_off);
  wr32(buf + 76, (uint32_t)strtab_off);
  wr32(buf + 80, (uint32_t)(off - strtab_off));
  wr32(buf + 84, (uint32_t)off);

  /* dep */
  wr32(buf + dep_off + 0, (uint32_t)dep_name_off);
  wr32(buf + dep_off + 4, 1);
  wr32(buf + dep_off + 8, 0);
  wr32(buf + dep_off + 12, 0);
  wr32(buf + dep_off + 16, 0);

  /* export */
  wr32(buf + export_off + 0, (uint32_t)exp_name_off);
  wr32(buf + export_off + 4, (uint32_t)exp_tag_off);
  wr32(buf + export_off + 8, 0);
  wr32(buf + export_off + 12, 0);

  wr32(buf + 88, 0);
  crc = ao_crc32(buf, off);
  wr32(buf + 88, crc);
  return off;
}

static void test_ao_modinfo_valid(void) {
  uint8_t buf[512];
  size_t len = build_valid_modinfo(buf, sizeof(buf));
  struct ao_modinfo_view v;
  int rc = ao_modinfo_parse(buf, len, &v);

  TEST_ASSERT_EQ_INT(0, rc);
  TEST_ASSERT(strcmp(v.name, "hello") == 0);
  TEST_ASSERT(strcmp(v.version, "1.2.3") == 0);
  TEST_ASSERT(strcmp(v.license, "MPL-2.0") == 0);
  TEST_ASSERT(strcmp(v.init_symbol, "atto_module_init") == 0);
  TEST_ASSERT(v.hdr->dep_count == 1);
  TEST_ASSERT(v.hdr->export_count == 1);
}

static void test_ao_modinfo_bad_magic(void) {
  uint8_t buf[512];
  size_t len = build_valid_modinfo(buf, sizeof(buf));
  struct ao_modinfo_view v;
  buf[0] ^= 0xff;
  TEST_ASSERT(ao_modinfo_parse(buf, len, &v) != 0);
}

static void test_ao_modinfo_bad_version(void) {
  uint8_t buf[512];
  size_t len = build_valid_modinfo(buf, sizeof(buf));
  struct ao_modinfo_view v;
  wr16(buf + 4, 2);
  wr32(buf + 88, 0);
  wr32(buf + 88, ao_crc32(buf, len));
  TEST_ASSERT_EQ_INT(-EINVAL, ao_modinfo_parse(buf, len, &v));
}

static void test_ao_modinfo_unknown_abi(void) {
  uint8_t buf[512];
  size_t len = build_valid_modinfo(buf, sizeof(buf));
  struct ao_modinfo_view v;
  wr32(buf + 8, 99);
  wr32(buf + 88, 0);
  wr32(buf + 88, ao_crc32(buf, len));
  TEST_ASSERT_EQ_INT(-EPROTONOSUPPORT, ao_modinfo_parse(buf, len, &v));
}

static void test_ao_modinfo_truncated(void) {
  uint8_t buf[512];
  size_t len = build_valid_modinfo(buf, sizeof(buf));
  struct ao_modinfo_view v;
  TEST_ASSERT(ao_modinfo_parse(buf, len - 1, &v) != 0);
  TEST_ASSERT(ao_modinfo_parse(buf, 16, &v) != 0);
}

static void test_ao_modinfo_bad_crc(void) {
  uint8_t buf[512];
  size_t len = build_valid_modinfo(buf, sizeof(buf));
  struct ao_modinfo_view v;
  buf[100] ^= 0x01;
  TEST_ASSERT_EQ_INT(-EINVAL, ao_modinfo_parse(buf, len, &v));
}

static void test_ao_modinfo_bad_name(void) {
  uint8_t buf[512];
  size_t len = build_valid_modinfo(buf, sizeof(buf));
  struct ao_modinfo_view v;
  /* name is at name_off; first char 'h' -> '9' makes invalid name */
  /* find "hello" */
  size_t i;
  for (i = 0; i + 5 < len; i++) {
    if (memcmp(buf + i, "hello", 5) == 0) {
      buf[i] = '9';
      break;
    }
  }
  wr32(buf + 88, 0);
  wr32(buf + 88, ao_crc32(buf, len));
  TEST_ASSERT_EQ_INT(-EINVAL, ao_modinfo_parse(buf, len, &v));
}

static void test_ao_modinfo_version_mismatch(void) {
  uint8_t buf[512];
  size_t len = build_valid_modinfo(buf, sizeof(buf));
  struct ao_modinfo_view v;
  wr32(buf + 12, 2); /* major now 2 but string says 1.2.3 */
  wr32(buf + 88, 0);
  wr32(buf + 88, ao_crc32(buf, len));
  TEST_ASSERT_EQ_INT(-EINVAL, ao_modinfo_parse(buf, len, &v));
}

static void test_ao_modinfo_unknown_flags(void) {
  uint8_t buf[512];
  size_t len = build_valid_modinfo(buf, sizeof(buf));
  struct ao_modinfo_view v;
  wr32(buf + 24, 0x80000000u);
  wr32(buf + 88, 0);
  wr32(buf + 88, ao_crc32(buf, len));
  TEST_ASSERT_EQ_INT(-EINVAL, ao_modinfo_parse(buf, len, &v));
}

static void test_ao_modinfo_missing_name(void) {
  uint8_t buf[512];
  size_t len = build_valid_modinfo(buf, sizeof(buf));
  struct ao_modinfo_view v;
  wr32(buf + 28, 0);
  wr32(buf + 88, 0);
  wr32(buf + 88, ao_crc32(buf, len));
  TEST_ASSERT_EQ_INT(-EINVAL, ao_modinfo_parse(buf, len, &v));
}

static void test_ao_modinfo_bad_strtab(void) {
  uint8_t buf[512];
  size_t len = build_valid_modinfo(buf, sizeof(buf));
  struct ao_modinfo_view v;
  /* strtab must start with NUL */
  size_t strtab_off = rd_le32(buf + 76);
  (void)strtab_off;
  /* break by making strtab_off point to non-nul */
  buf[strtab_off] = 'x';
  wr32(buf + 88, 0);
  wr32(buf + 88, ao_crc32(buf, len));
  TEST_ASSERT_EQ_INT(-EINVAL, ao_modinfo_parse(buf, len, &v));
}

static void test_ao_modinfo_duplicate_export_names(void) {
  /* build a blob with two exports with same name */
  uint8_t buf[512];
  size_t dep_off = 92;
  size_t export_off = dep_off; /* no deps */
  size_t strtab_off = export_off + 32;
  size_t off = strtab_off;
  size_t name_off, ver_off, lic_off, exp_name_off, exp_tag_off;
  uint32_t crc;

  memset(buf, 0, sizeof(buf));
  buf[off++] = 0;
  name_off = add_str(buf, &off, "hello");
  ver_off = add_str(buf, &off, "1.0.0");
  lic_off = add_str(buf, &off, "MPL-2.0");
  exp_name_off = add_str(buf, &off, "dup");
  exp_tag_off = add_str(buf, &off, "atto-1");

  wr32(buf + 0, ATTO_MODINFO_MAGIC);
  wr16(buf + 4, 1);
  wr16(buf + 6, 92);
  wr32(buf + 8, 1);
  wr32(buf + 12, 1);
  wr32(buf + 16, 0);
  wr32(buf + 20, 0);
  wr32(buf + 24, 0);
  wr32(buf + 28, (uint32_t)name_off);
  wr32(buf + 32, (uint32_t)ver_off);
  wr32(buf + 36, (uint32_t)lic_off);
  wr32(buf + 52, 0);
  wr32(buf + 56, 0);
  wr32(buf + 60, 2);
  wr32(buf + 64, (uint32_t)export_off);
  wr32(buf + 76, (uint32_t)strtab_off);
  wr32(buf + 80, (uint32_t)(off - strtab_off));
  wr32(buf + 84, (uint32_t)off);
  /* export 1 */
  wr32(buf + export_off + 0, (uint32_t)exp_name_off);
  wr32(buf + export_off + 4, (uint32_t)exp_tag_off);
  /* export 2 same name */
  wr32(buf + export_off + 16 + 0, (uint32_t)exp_name_off);
  wr32(buf + export_off + 16 + 4, (uint32_t)exp_tag_off);
  wr32(buf + 88, 0);
  crc = ao_crc32(buf, off);
  wr32(buf + 88, crc);
  {
    struct ao_modinfo_view v;
    TEST_ASSERT_EQ_INT(-EEXIST, ao_modinfo_parse(buf, off, &v));
  }
}

void test_ao_modinfo(void) {
  test_ao_modinfo_valid();
  test_ao_modinfo_bad_magic();
  test_ao_modinfo_bad_version();
  test_ao_modinfo_unknown_abi();
  test_ao_modinfo_truncated();
  test_ao_modinfo_bad_crc();
  test_ao_modinfo_bad_name();
  test_ao_modinfo_version_mismatch();
  test_ao_modinfo_unknown_flags();
  test_ao_modinfo_missing_name();
  test_ao_modinfo_bad_strtab();
  test_ao_modinfo_duplicate_export_names();
}
