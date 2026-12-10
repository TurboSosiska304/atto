/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/partition.h>

#include "test.h"

#include <stddef.h>
#include <stdint.h>
#include <string.h>

static void write_le16(uint8_t *p, uint16_t value) {
  p[0] = (uint8_t)(value & 0xffU);
  p[1] = (uint8_t)((value >> 8) & 0xffU);
}

static void write_le32(uint8_t *p, uint32_t value) {
  p[0] = (uint8_t)(value & 0xffU);
  p[1] = (uint8_t)((value >> 8) & 0xffU);
  p[2] = (uint8_t)((value >> 16) & 0xffU);
  p[3] = (uint8_t)((value >> 24) & 0xffU);
}

static void write_mbr_entry(uint8_t *sector, size_t index, uint8_t type,
                            uint32_t first_lba, uint32_t sectors) {
  uint8_t *entry = sector + 446 + index * 16;

  memset(entry, 0, 16);
  entry[4] = type;
  write_le32(entry + 8, first_lba);
  write_le32(entry + 12, sectors);
}

void test_partition_mbr_signature(void) {
  uint8_t sector[512];

  memset(sector, 0, sizeof(sector));
  TEST_ASSERT(!partition_has_mbr_signature(sector));
  write_le16(sector + 510, 0xaa55);
  TEST_ASSERT(partition_has_mbr_signature(sector));
  TEST_ASSERT(!partition_has_mbr_signature(NULL));
}

void test_partition_mbr_protective(void) {
  uint8_t sector[512];

  memset(sector, 0, sizeof(sector));
  write_le16(sector + 510, 0xaa55);
  TEST_ASSERT(!partition_has_protective_mbr(sector));
  write_mbr_entry(sector, 0, 0xee, 1, 0xffffffffU);
  TEST_ASSERT(partition_has_protective_mbr(sector));
}

void test_partition_parse_mbr_entries(void) {
  uint8_t sector[512];
  struct partition_mbr_entry entries[4];
  size_t count;

  memset(sector, 0, sizeof(sector));
  write_le16(sector + 510, 0xaa55);
  write_mbr_entry(sector, 0, 0x83, 2048, 4096);
  write_mbr_entry(sector, 1, 0x00, 0, 0);
  write_mbr_entry(sector, 2, 0xee, 1, 100);
  write_mbr_entry(sector, 3, 0x07, 8192, 1024);

  count = partition_parse_mbr(sector, entries, 4);
  TEST_ASSERT_EQ_UINT(2, count);
  TEST_ASSERT_EQ_UINT(0x83, entries[0].type);
  TEST_ASSERT_EQ_UINT(2048, entries[0].first_lba);
  TEST_ASSERT_EQ_UINT(4096, entries[0].sector_count);
  TEST_ASSERT_EQ_UINT(0x07, entries[1].type);
  TEST_ASSERT_EQ_UINT(8192, entries[1].first_lba);
  TEST_ASSERT_EQ_UINT(1024, entries[1].sector_count);
}

void test_partition_parse_mbr_rejects_bad_sector(void) {
  uint8_t sector[512];
  struct partition_mbr_entry entries[4];

  memset(sector, 0, sizeof(sector));
  TEST_ASSERT_EQ_UINT(0, partition_parse_mbr(sector, entries, 4));
  TEST_ASSERT_EQ_UINT(0, partition_parse_mbr(NULL, entries, 4));

  write_le16(sector + 510, 0xaa55);
  write_mbr_entry(sector, 0, 0x83, 0, 100);
  TEST_ASSERT_EQ_UINT(0, partition_parse_mbr(sector, entries, 4));
}

void test_partition_crc32_known_vector(void) {
  static const uint8_t msg[] = "123456789";
  uint32_t crc = partition_crc32(msg, 9);

  TEST_ASSERT_EQ_UINT(0xcbf43926U, crc);
}
