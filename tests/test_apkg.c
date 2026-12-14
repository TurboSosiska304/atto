/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/apkg.h>

#include "test.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

static void write_octal(char *dst, size_t n, uint64_t v) {
  size_t i;
  for (i = 0; i + 1 < n; i++)
    dst[i] = '0';
  dst[n - 1] = '\0';
  i = n - 2;
  do {
    dst[i--] = (char)('0' + (v & 7));
    v >>= 3;
  } while (v != 0 && i > 0);
}

static void make_tar_header(uint8_t *h, const char *name, const char *prefix,
                            uint32_t mode, uint64_t size, char typeflag,
                            const char *linkname) {
  size_t i;
  uint32_t sum = 0;

  memset(h, 0, 512);
  if (name != NULL)
    strncpy((char *)h, name, 100);
  write_octal((char *)h + 100, 8, mode);
  write_octal((char *)h + 108, 8, 0);
  write_octal((char *)h + 116, 8, 0);
  write_octal((char *)h + 124, 12, size);
  write_octal((char *)h + 136, 12, 0);
  memset(h + 148, ' ', 8);
  h[156] = (uint8_t)typeflag;
  if (linkname != NULL)
    strncpy((char *)h + 157, linkname, 100);
  memcpy(h + 257, "ustar\0", 6);
  memcpy(h + 263, "00", 2);
  if (prefix != NULL)
    strncpy((char *)h + 345, prefix, 155);

  for (i = 0; i < 512; i++)
    sum += h[i];
  {
    char tmp[8];
    memset(tmp, 0, sizeof(tmp));
    /* NUL + space format */
    snprintf(tmp, sizeof(tmp), "%06o", sum);
    memcpy(h + 148, tmp, 6);
    h[154] = '\0';
    h[155] = ' ';
  }
}

static void test_apkg_header_roundtrip(void) {
  struct apkg_header h;
  struct apkg_header out;
  uint8_t buf[APKG_HEADER_SIZE];

  memset(&h, 0, sizeof(h));
  memcpy(h.magic, APKG_MAGIC, APKG_MAGIC_LEN);
  h.version = APKG_VERSION;
  h.header_size = APKG_HEADER_SIZE;
  h.manifest_size = 123;
  h.payload_size = 456;
  h.signature_size = APKG_SIG_LEN;
  h.flags = 0;

  TEST_ASSERT_EQ_INT(0, apkg_header_encode(&h, buf));
  TEST_ASSERT_EQ_INT(0, apkg_parse_header(buf, sizeof(buf), &out));
  TEST_ASSERT_EQ_UINT(APKG_VERSION, out.version);
  TEST_ASSERT_EQ_UINT(123, out.manifest_size);
  TEST_ASSERT_EQ_UINT(456, out.payload_size);
  TEST_ASSERT_EQ_UINT(APKG_SIG_LEN, out.signature_size);
}

static void test_apkg_header_rejects_bad_magic(void) {
  uint8_t buf[APKG_HEADER_SIZE];
  struct apkg_header h;
  struct apkg_header out;

  memset(&h, 0, sizeof(h));
  memcpy(h.magic, APKG_MAGIC, APKG_MAGIC_LEN);
  h.version = APKG_VERSION;
  h.header_size = APKG_HEADER_SIZE;
  h.signature_size = APKG_SIG_LEN;
  apkg_header_encode(&h, buf);
  buf[0] ^= 0xff;
  TEST_ASSERT_EQ_INT(-1, apkg_parse_header(buf, sizeof(buf), &out));
}

static void test_apkg_path_safety(void) {
  TEST_ASSERT(apkg_path_is_safe("usr/bin/hello"));
  TEST_ASSERT(apkg_path_is_safe("etc/apkg.conf"));
  TEST_ASSERT(!apkg_path_is_safe(""));
  TEST_ASSERT(!apkg_path_is_safe("/abs"));
  TEST_ASSERT(!apkg_path_is_safe("../x"));
  TEST_ASSERT(!apkg_path_is_safe("a/../b"));
  TEST_ASSERT(!apkg_path_is_safe("a//b"));
  TEST_ASSERT(!apkg_path_is_safe("a/./b"));
  TEST_ASSERT(!apkg_path_is_safe("a\\b"));
}

static void test_apkg_manifest_parse(void) {
  const char *m = "apkg-manifest-v1\n"
                  "name hello\n"
                  "version 1.2.3\n"
                  "arch x86_64\n"
                  "summary Hello\n"
                  "payload_sha256 0123456789abcdef0123456789abcdef"
                  "0123456789abcdef0123456789abcdef\n"
                  "payload_size 10\n"
                  "file 420 5 00112233445566778899aabbccddeeff"
                  "00112233445566778899aabbccddeeff bin/hello\n";
  struct apkg_manifest out;

  TEST_ASSERT_EQ_INT(0, apkg_manifest_parse(m, strlen(m), &out));
  TEST_ASSERT(strcmp(out.name, "hello") == 0);
  TEST_ASSERT(strcmp(out.version, "1.2.3") == 0);
  TEST_ASSERT_EQ_UINT(1, out.file_count);
  TEST_ASSERT_EQ_UINT(APKG_FILE_REG, (unsigned int)out.files[0].type);
  TEST_ASSERT(strcmp(out.files[0].path, "bin/hello") == 0);
}

static void test_apkg_manifest_rejects_bad_path(void) {
  const char *m = "apkg-manifest-v1\n"
                  "name bad\n"
                  "version 1\n"
                  "arch x86_64\n"
                  "summary bad\n"
                  "payload_sha256 0123456789abcdef0123456789abcdef"
                  "0123456789abcdef0123456789abcdef\n"
                  "payload_size 0\n"
                  "file 420 0 00000000000000000000000000000000"
                  "00000000000000000000000000000000 ../evil\n";
  struct apkg_manifest out;
  TEST_ASSERT_EQ_INT(-1, apkg_manifest_parse(m, strlen(m), &out));
}

static void test_apkg_version_cmp(void) {
  TEST_ASSERT(apkg_version_cmp("1.2.3", "1.2.3") == 0);
  TEST_ASSERT(apkg_version_cmp("1.2.10", "1.2.2") > 0);
  TEST_ASSERT(apkg_version_cmp("1.2", "1.2.1") < 0);
  TEST_ASSERT(apkg_version_cmp("2.0", "1.9.9") > 0);
}

static void test_apkg_dep_satisfied(void) {
  TEST_ASSERT(apkg_dep_satisfied("1.2.3", ">=", "1.2.0") == 1);
  TEST_ASSERT(apkg_dep_satisfied("1.2.3", "=", "1.2.3") == 1);
  TEST_ASSERT(apkg_dep_satisfied("1.2.3", "<=", "1.2.2") == 0);
  TEST_ASSERT(apkg_dep_satisfied("1.2.3", "", "9.9.9") == 1);
}

static void test_apkg_tar_roundtrip(void) {
  uint8_t buf[1024];
  size_t off = 0;
  struct apkg_tar_entry te;
  const uint8_t *data = NULL;
  int rc;

  memset(buf, 0, sizeof(buf));
  make_tar_header(buf, "hello.txt", NULL, 0644, 5, '0', NULL);
  memcpy(buf + 512, "hello", 5);
  /* two zero blocks end */
  rc = apkg_tar_next(buf, sizeof(buf), &off, &te, &data);
  TEST_ASSERT_EQ_INT(0, rc);
  TEST_ASSERT(strcmp(te.name, "hello.txt") == 0);
  TEST_ASSERT_EQ_UINT(5, te.size);
  TEST_ASSERT_EQ_INT('0', te.typeflag);
  TEST_ASSERT(data != NULL);
  TEST_ASSERT(memcmp(data, "hello", 5) == 0);

  rc = apkg_tar_next(buf, sizeof(buf), &off, &te, &data);
  TEST_ASSERT_EQ_INT(1, rc);
}

static void test_apkg_signing_payload(void) {
  uint8_t mh[32];
  uint8_t ph[32];
  char out[256];
  size_t len = 0;

  memset(mh, 0x11, sizeof(mh));
  memset(ph, 0x22, sizeof(ph));
  TEST_ASSERT_EQ_INT(
      0, apkg_signing_payload(mh, ph, 10, 20, out, sizeof(out), &len));
  TEST_ASSERT(strstr(out, "ATPKG-SIGN-V1") != NULL);
  TEST_ASSERT(strstr(out, "manifest-sha256=") != NULL);
  TEST_ASSERT(strstr(out, "payload-sha256=") != NULL);
  TEST_ASSERT(strstr(out, "manifest-size=10") != NULL);
  TEST_ASSERT(strstr(out, "payload-size=20") != NULL);
}

void test_apkg(void) {
  test_apkg_header_roundtrip();
  test_apkg_header_rejects_bad_magic();
  test_apkg_path_safety();
  test_apkg_manifest_parse();
  test_apkg_manifest_rejects_bad_path();
  test_apkg_version_cmp();
  test_apkg_dep_satisfied();
  test_apkg_tar_roundtrip();
  test_apkg_signing_payload();
}
