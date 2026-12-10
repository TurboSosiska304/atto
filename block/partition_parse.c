/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/partition.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define MBR_SIGNATURE 0xaa55U
#define MBR_PARTITION_OFFSET 446U
#define MBR_PARTITION_COUNT 4U
#define MBR_PARTITION_SIZE 16U
#define MBR_TYPE_PROTECTIVE 0xeeU
#define MBR_TYPE_EMPTY 0x00U

static uint16_t read_le16(const uint8_t *p) {
  return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static uint32_t read_le32(const uint8_t *p) {
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
         ((uint32_t)p[3] << 24);
}

uint32_t partition_crc32(const void *data, size_t size) {
  const uint8_t *bytes = (const uint8_t *)data;
  uint32_t crc = 0xFFFFFFFFU;
  size_t index;

  for (index = 0; index < size; index++) {
    uint32_t value = (crc ^ bytes[index]) & 0xFFU;
    uint32_t bit;

    for (bit = 0; bit < 8; bit++) {
      uint32_t mask = (uint32_t)-(int32_t)(value & 1U);

      value = (value >> 1) ^ (0xedb88320U & mask);
    }
    crc = (crc >> 8) ^ value;
  }

  return ~crc;
}

bool partition_has_mbr_signature(const uint8_t *sector) {
  if (sector == NULL)
    return false;
  return read_le16(sector + 510) == MBR_SIGNATURE;
}

bool partition_has_protective_mbr(const uint8_t *sector) {
  uint32_t index;

  if (sector == NULL)
    return false;

  for (index = 0; index < MBR_PARTITION_COUNT; index++) {
    const uint8_t *entry =
        sector + MBR_PARTITION_OFFSET + index * MBR_PARTITION_SIZE;
    uint8_t type = entry[4];

    if (type == MBR_TYPE_PROTECTIVE)
      return true;
  }

  return false;
}

size_t partition_parse_mbr(const uint8_t *sector,
                           struct partition_mbr_entry *out,
                           size_t max_entries) {
  uint32_t index;
  size_t count = 0;

  if (sector == NULL || out == NULL || max_entries == 0)
    return 0;
  if (!partition_has_mbr_signature(sector))
    return 0;

  for (index = 0; index < MBR_PARTITION_COUNT && count < max_entries; index++) {
    const uint8_t *entry =
        sector + MBR_PARTITION_OFFSET + index * MBR_PARTITION_SIZE;
    uint8_t type = entry[4];
    uint32_t first_lba = read_le32(entry + 8);
    uint32_t sector_count = read_le32(entry + 12);

    if (type == MBR_TYPE_EMPTY)
      continue;
    if (type == MBR_TYPE_PROTECTIVE)
      continue;
    if (sector_count == 0)
      continue;
    if (first_lba == 0)
      continue;

    out[count].type = type;
    out[count].first_lba = first_lba;
    out[count].sector_count = sector_count;
    count++;
  }

  return count;
}
