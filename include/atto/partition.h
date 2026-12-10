/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#pragma once

#include <atto/block.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

struct partition_mbr_entry {
  uint8_t type;
  uint32_t first_lba;
  uint32_t sector_count;
};

/**
 * Scan whole block devices for MBR or GPT partition tables and register
 * discovered partitions as block devices.
 */
void partition_scan_all(void);

uint32_t partition_crc32(const void *data, size_t size);
bool partition_has_mbr_signature(const uint8_t *sector);
bool partition_has_protective_mbr(const uint8_t *sector);
size_t partition_parse_mbr(const uint8_t *sector,
                           struct partition_mbr_entry *out, size_t max_entries);
