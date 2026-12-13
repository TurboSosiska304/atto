/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#pragma once

#include <atto/block.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

struct iso9660_pvd {
  uint32_t logical_block_size;
  uint32_t path_table_size;
  uint32_t path_table_lba_le;
  uint32_t path_table_lba_be;
  uint32_t root_extent_lba;
  uint32_t root_data_len;
  uint32_t volume_space_size;
  uint8_t name_flags;
};

struct iso9660_dir_record {
  uint32_t extent_lba;
  uint32_t data_len;
  uint8_t flags;
  uint8_t file_id_len;
  uint8_t name_len;
  char name[256];
  uint32_t mode;
  uint32_t uid;
  uint32_t gid;
  bool has_mode;
  bool has_name;
};

uint16_t iso9660_rd_le16(const uint8_t *p);
uint16_t iso9660_rd_be16(const uint8_t *p);
uint32_t iso9660_rd_le32(const uint8_t *p);
uint32_t iso9660_rd_be32(const uint8_t *p);
uint32_t iso9660_rd_u32_both(const uint8_t *p);
uint16_t iso9660_rd_u16_both(const uint8_t *p);

int iso9660_parse_pvd(const uint8_t *sector, struct iso9660_pvd *out);
int iso9660_parse_dir_record(const uint8_t *buf, size_t size, size_t offset,
                             struct iso9660_dir_record *out, size_t *record_len,
                             bool joliet);

bool iso9660_name_is_dot(const struct iso9660_dir_record *rec);

bool iso9660_probe(struct block_device *device);
bool iso9660_mount(struct block_device *device, const char *mount_path);
