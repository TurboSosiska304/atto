/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/errno.h>
#include <atto/iso9660.h>

#include "test.h"

#include <stddef.h>
#include <stdint.h>
#include <string.h>

static void wr_le16(uint8_t *p, uint16_t v) {
  p[0] = (uint8_t)(v & 0xFFU);
  p[1] = (uint8_t)((v >> 8) & 0xFFU);
}

static void wr_be16(uint8_t *p, uint16_t v) {
  p[0] = (uint8_t)((v >> 8) & 0xFFU);
  p[1] = (uint8_t)(v & 0xFFU);
}

static void wr_u16_both(uint8_t *p, uint16_t v) {
  wr_le16(p, v);
  wr_be16(p + 2, v);
}

static void wr_le32(uint8_t *p, uint32_t v) {
  p[0] = (uint8_t)(v & 0xFFU);
  p[1] = (uint8_t)((v >> 8) & 0xFFU);
  p[2] = (uint8_t)((v >> 16) & 0xFFU);
  p[3] = (uint8_t)((v >> 24) & 0xFFU);
}

static void wr_be32(uint8_t *p, uint32_t v) {
  p[0] = (uint8_t)((v >> 24) & 0xFFU);
  p[1] = (uint8_t)((v >> 16) & 0xFFU);
  p[2] = (uint8_t)((v >> 8) & 0xFFU);
  p[3] = (uint8_t)(v & 0xFFU);
}

static void wr_u32_both(uint8_t *p, uint32_t v) {
  wr_le32(p, v);
  wr_be32(p + 4, v);
}

static void make_pvd(uint8_t *sector) {
  memset(sector, 0, 2048);
  sector[0] = 1;
  memcpy(sector + 1, "CD001", 5);
  sector[6] = 1;
  wr_u32_both(sector + 80, 100);   /* volume space size */
  wr_u16_both(sector + 120, 1);    /* volume set size */
  wr_u16_both(sector + 124, 1);    /* volume seq */
  wr_u16_both(sector + 128, 2048); /* logical block size */
  wr_u32_both(sector + 132, 10);   /* path table size */
  wr_le32(sector + 140, 20);
  wr_be32(sector + 148, 21);
  /* root directory record at 156 */
  sector[156 + 0] = 34;
  wr_u32_both(sector + 156 + 2, 23);    /* extent */
  wr_u32_both(sector + 156 + 10, 2048); /* data len */
  sector[156 + 25] = 0x02;
  sector[156 + 32] = 1;
  sector[156 + 33] = 0;
}

void test_iso9660_parse_pvd_valid(void) {
  uint8_t sector[2048];
  struct iso9660_pvd pvd;
  int r;

  make_pvd(sector);
  r = iso9660_parse_pvd(sector, &pvd);
  TEST_ASSERT_EQ_INT(0, r);
  TEST_ASSERT_EQ_UINT(2048, pvd.logical_block_size);
  TEST_ASSERT_EQ_UINT(100, pvd.volume_space_size);
  TEST_ASSERT_EQ_UINT(23, pvd.root_extent_lba);
  TEST_ASSERT_EQ_UINT(2048, pvd.root_data_len);
}

void test_iso9660_parse_pvd_rejects_bad_magic(void) {
  uint8_t sector[2048];
  struct iso9660_pvd pvd;

  make_pvd(sector);
  sector[1] = 'X';
  TEST_ASSERT_EQ_INT(-EINVAL, iso9660_parse_pvd(sector, &pvd));

  make_pvd(sector);
  sector[0] = 2;
  TEST_ASSERT_EQ_INT(-EINVAL, iso9660_parse_pvd(sector, &pvd));
}

void test_iso9660_parse_pvd_rejects_bad_block_size(void) {
  uint8_t sector[2048];
  struct iso9660_pvd pvd;

  make_pvd(sector);
  wr_u16_both(sector + 128, 1234);
  TEST_ASSERT_EQ_INT(-EINVAL, iso9660_parse_pvd(sector, &pvd));
}

void test_iso9660_parse_dir_record_plain_version_suffix(void) {
  uint8_t rec[64];
  struct iso9660_dir_record out;
  size_t rec_len = 0;
  int r;

  memset(rec, 0, sizeof(rec));
  rec[0] = 44;
  wr_u32_both(rec + 2, 77);
  wr_u32_both(rec + 10, 512);
  rec[25] = 0;
  rec[32] = 11; /* "HELLO.TXT;1" */
  memcpy(rec + 33, "HELLO.TXT;1", 11);

  r = iso9660_parse_dir_record(rec, sizeof(rec), 0, &out, &rec_len, false);
  TEST_ASSERT_EQ_INT(0, r);
  TEST_ASSERT_EQ_UINT(44, (unsigned int)rec_len);
  TEST_ASSERT_EQ_UINT(77, out.extent_lba);
  TEST_ASSERT_EQ_UINT(512, out.data_len);
  TEST_ASSERT(strcmp(out.name, "hello.txt") == 0);
  TEST_ASSERT_EQ_INT(0, (out.flags & 0x02U) != 0);
}

void test_iso9660_parse_dir_record_malformed_length(void) {
  uint8_t rec[64];
  struct iso9660_dir_record out;
  size_t rec_len = 0;

  memset(rec, 0, sizeof(rec));
  rec[0] = 10; /* too small */
  TEST_ASSERT_EQ_INT(-EINVAL, iso9660_parse_dir_record(rec, sizeof(rec), 0,
                                                       &out, &rec_len, false));

  memset(rec, 0, sizeof(rec));
  rec[0] = 40;
  rec[32] = 50; /* name longer than record */
  TEST_ASSERT_EQ_INT(-EINVAL, iso9660_parse_dir_record(rec, sizeof(rec), 0,
                                                       &out, &rec_len, false));
}

void test_iso9660_parse_dir_record_zero_padding(void) {
  uint8_t rec[64];
  struct iso9660_dir_record out;
  size_t rec_len = 99;

  memset(rec, 0, sizeof(rec));
  rec[0] = 0;
  TEST_ASSERT_EQ_INT(-EAGAIN, iso9660_parse_dir_record(rec, sizeof(rec), 0,
                                                       &out, &rec_len, false));
  TEST_ASSERT_EQ_UINT(0, (unsigned int)rec_len);
}

void test_iso9660_parse_dir_record_rock_ridge_nm(void) {
  uint8_t rec[80];
  struct iso9660_dir_record out;
  size_t rec_len = 0;
  int r;
  size_t su;

  memset(rec, 0, sizeof(rec));
  rec[0] = 72;
  wr_u32_both(rec + 2, 5);
  wr_u32_both(rec + 10, 100);
  rec[25] = 0;
  rec[32] = 5;
  memcpy(rec + 33, "HELLO", 5);
  su = 33 + 5; /* odd name len => no padding byte, su starts at 38 */
  /* NM entry: "NM", len=12, ver=1, flags=0, name="longname.txt" */
  rec[su + 0] = 'N';
  rec[su + 1] = 'M';
  rec[su + 2] = 17;
  rec[su + 3] = 1;
  rec[su + 4] = 0;
  memcpy(rec + su + 5, "longname.txt", 12);

  r = iso9660_parse_dir_record(rec, sizeof(rec), 0, &out, &rec_len, false);
  TEST_ASSERT_EQ_INT(0, r);
  TEST_ASSERT(strcmp(out.name, "longname.txt") == 0);
  TEST_ASSERT(out.has_name);
}

void test_iso9660_parse_dir_record_rock_ridge_px(void) {
  uint8_t rec[96];
  struct iso9660_dir_record out;
  size_t rec_len = 0;
  int r;
  size_t su;

  memset(rec, 0, sizeof(rec));
  rec[0] = 80;
  wr_u32_both(rec + 2, 9);
  wr_u32_both(rec + 10, 100);
  rec[25] = 0x02;
  rec[32] = 1;
  rec[33] = 0; /* will be treated as dot; but we test PX parsing separately */
  /* Use a normal name instead */
  rec[32] = 4;
  memcpy(rec + 33, "DIR1", 4);
  su = 33 + 4;
  if ((rec[32] % 2U) == 0)
    su++;

  rec[su + 0] = 'P';
  rec[su + 1] = 'X';
  rec[su + 2] = 36;
  rec[su + 3] = 1;
  wr_u32_both(rec + su + 4, 0755);  /* mode */
  wr_u32_both(rec + su + 12, 1);    /* links */
  wr_u32_both(rec + su + 20, 1000); /* uid */
  wr_u32_both(rec + su + 28, 2000); /* gid */

  r = iso9660_parse_dir_record(rec, sizeof(rec), 0, &out, &rec_len, false);
  TEST_ASSERT_EQ_INT(0, r);
  TEST_ASSERT(out.has_mode);
  TEST_ASSERT_EQ_UINT(0755, out.mode);
  TEST_ASSERT_EQ_UINT(1000, out.uid);
  TEST_ASSERT_EQ_UINT(2000, out.gid);
  TEST_ASSERT(strcmp(out.name, "dir1") == 0);
}
