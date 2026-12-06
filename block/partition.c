/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/block.h>
#include <atto/errno.h>
#include <atto/partition.h>
#include <atto/printk.h>
#include <atto/string.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define MBR_SIGNATURE 0xaa55U
#define MBR_PARTITION_OFFSET 446U
#define MBR_PARTITION_COUNT 4U
#define MBR_PARTITION_SIZE 16U
#define MBR_TYPE_PROTECTIVE 0xeeU
#define MBR_TYPE_EMPTY 0x00U

#define GPT_SIGNATURE "EFI PART"
#define GPT_SIGNATURE_LEN 8U
#define GPT_REVISION 0x00010000U
#define GPT_HEADER_MIN_SIZE 92U
#define GPT_MIN_ENTRY_SIZE 128U
#define GPT_MAX_ENTRIES 256U

#define PARTITION_MAX_DEVICES 32

struct mbr_entry {
  uint8_t status;
  uint8_t first_chs[3];
  uint8_t type;
  uint8_t last_chs[3];
  uint32_t first_lba;
  uint32_t sector_count;
};

struct gpt_header {
  char signature[8];
  uint32_t revision;
  uint32_t header_size;
  uint32_t header_crc32;
  uint32_t reserved;
  uint64_t current_lba;
  uint64_t backup_lba;
  uint64_t first_usable_lba;
  uint64_t last_usable_lba;
  uint8_t disk_guid[16];
  uint64_t partition_entry_lba;
  uint32_t num_partition_entries;
  uint32_t size_of_partition_entry;
  uint32_t partition_entry_array_crc32;
};

static struct block_device partition_devices[PARTITION_MAX_DEVICES];
static uint32_t partition_device_count;

static uint32_t read_le32(const uint8_t *p) {
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
         ((uint32_t)p[3] << 24);
}

static uint64_t read_le64(const uint8_t *p) {
  return (uint64_t)read_le32(p) | ((uint64_t)read_le32(p + 4) << 32);
}

static uint16_t read_le16(const uint8_t *p) {
  return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static uint32_t crc32(const void *data, size_t size) {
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

static bool guid_is_zero(const uint8_t *guid) {
  size_t index;

  for (index = 0; index < 16; index++) {
    if (guid[index] != 0)
      return false;
  }

  return true;
}

static int partition_read(struct block_device *device, uint64_t lba,
                          void *buffer, size_t count) {
  struct block_device *parent;

  if (device == NULL)
    return -EINVAL;

  parent = (struct block_device *)device->parent;
  if (parent == NULL)
    return -EINVAL;
  if (lba > device->sectors || (uint64_t)count > device->sectors - lba)
    return -EIO;
  if (lba > UINT64_MAX - device->start_lba)
    return -EIO;

  return block_read(parent, device->start_lba + lba, buffer, count);
}

static int partition_write(struct block_device *device, uint64_t lba,
                           const void *buffer, size_t count) {
  struct block_device *parent;

  if (device == NULL)
    return -EINVAL;

  parent = (struct block_device *)device->parent;
  if (parent == NULL)
    return -EINVAL;
  if (lba > device->sectors || (uint64_t)count > device->sectors - lba)
    return -EIO;
  if (lba > UINT64_MAX - device->start_lba)
    return -EIO;

  return block_write(parent, device->start_lba + lba, buffer, count);
}

static const struct block_ops partition_ops = {
    .read = partition_read,
    .write = partition_write,
};

static bool make_partition_name(char *name, size_t name_size,
                                const char *parent_name, uint32_t index) {
  size_t parent_len;
  size_t pos;
  char suffix[8];
  size_t suffix_len = 0;
  uint32_t value = index;
  bool use_p = false;

  if (name == NULL || parent_name == NULL || index == 0)
    return false;

  parent_len = strlen(parent_name);
  if (parent_len == 0 || parent_len >= name_size)
    return false;

  /* NVMe style names include "nvme" and need a 'p' separator. */
  {
    const char *cursor = parent_name;

    while (*cursor != '\0') {
      if (cursor[0] == 'n' && cursor[1] == 'v' && cursor[2] == 'm' &&
          cursor[3] == 'e') {
        use_p = true;
        break;
      }
      cursor++;
    }
  }

  if (value == 0) {
    suffix[suffix_len++] = '0';
  } else {
    char digits[8];
    size_t digits_len = 0;

    while (value > 0 && digits_len < sizeof(digits)) {
      digits[digits_len++] = (char)('0' + (value % 10U));
      value /= 10U;
    }
    while (digits_len > 0)
      suffix[suffix_len++] = digits[--digits_len];
  }
  suffix[suffix_len] = '\0';

  pos = 0;
  memcpy(name + pos, parent_name, parent_len);
  pos += parent_len;
  if (use_p) {
    if (pos + 1 >= name_size)
      return false;
    name[pos++] = 'p';
  }
  if (pos + suffix_len >= name_size)
    return false;
  memcpy(name + pos, suffix, suffix_len + 1);
  return true;
}

static void register_partition(struct block_device *parent, uint64_t first_lba,
                               uint64_t sectors, uint32_t index) {
  struct block_device *device;

  if (parent == NULL || sectors == 0)
    return;
  if (partition_device_count >= PARTITION_MAX_DEVICES) {
    printk("atto: partition limit reached\n");
    return;
  }
  if (first_lba >= parent->sectors || sectors > parent->sectors - first_lba) {
    printk("atto: partition outside device %s\n", parent->name);
    return;
  }

  device = &partition_devices[partition_device_count];
  memset(device, 0, sizeof(*device));
  if (!make_partition_name(device->name, sizeof(device->name), parent->name,
                           index)) {
    printk("atto: partition name too long for %s\n", parent->name);
    return;
  }

  device->sectors = sectors;
  device->sector_size = parent->sector_size;
  device->read_only = parent->read_only;
  device->is_partition = true;
  device->start_lba = first_lba;
  device->parent = parent;
  device->ops = &partition_ops;
  device->private_data = NULL;
  device->next = NULL;

  if (!block_register(device)) {
    printk("atto: failed to register partition %s\n", device->name);
    return;
  }

  partition_device_count++;
  printk("atto: partition %s start=%u sectors=%u\n", device->name,
         (unsigned int)first_lba, (unsigned int)sectors);
}

static bool read_sector(struct block_device *device, uint64_t lba,
                        uint8_t *buffer, size_t buffer_size) {
  int result;

  if (device == NULL || buffer == NULL || device->sector_size == 0)
    return false;
  if (buffer_size < device->sector_size)
    return false;

  result = block_read(device, lba, buffer, 1);
  return result == 0;
}

static void parse_mbr_entries(struct block_device *device,
                              const uint8_t *sector) {
  uint32_t index;
  uint32_t part_index = 1;

  for (index = 0; index < MBR_PARTITION_COUNT; index++) {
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

    register_partition(device, first_lba, sector_count, part_index);
    part_index++;
  }
}

static bool parse_gpt(struct block_device *device, const uint8_t *lba1) {
  struct gpt_header header;
  uint32_t stored_crc;
  uint32_t computed_crc;
  uint64_t entries_bytes;
  uint64_t sectors_needed;
  uint64_t sector_index;
  uint32_t entry_index;
  uint32_t part_index = 1;
  static uint8_t sector_buf[BLOCK_MAX_SECTOR_SIZE];

  if (memcmp(lba1, GPT_SIGNATURE, GPT_SIGNATURE_LEN) != 0)
    return false;

  memset(&header, 0, sizeof(header));
  memcpy(header.signature, lba1, GPT_SIGNATURE_LEN);
  header.revision = read_le32(lba1 + 8);
  header.header_size = read_le32(lba1 + 12);
  header.header_crc32 = read_le32(lba1 + 16);
  header.current_lba = read_le64(lba1 + 24);
  header.first_usable_lba = read_le64(lba1 + 40);
  header.last_usable_lba = read_le64(lba1 + 48);
  header.partition_entry_lba = read_le64(lba1 + 72);
  header.num_partition_entries = read_le32(lba1 + 80);
  header.size_of_partition_entry = read_le32(lba1 + 84);
  header.partition_entry_array_crc32 = read_le32(lba1 + 88);

  if (header.revision != GPT_REVISION) {
    printk("atto: gpt unsupported revision on %s\n", device->name);
    return false;
  }
  if (header.header_size < GPT_HEADER_MIN_SIZE ||
      header.header_size > device->sector_size) {
    printk("atto: gpt bad header size on %s\n", device->name);
    return false;
  }
  if (header.size_of_partition_entry < GPT_MIN_ENTRY_SIZE ||
      header.size_of_partition_entry > 512) {
    printk("atto: gpt bad entry size on %s\n", device->name);
    return false;
  }
  if (header.num_partition_entries == 0 ||
      header.num_partition_entries > GPT_MAX_ENTRIES) {
    printk("atto: gpt bad entry count on %s\n", device->name);
    return false;
  }
  if (header.current_lba != 1)
    return false;

  stored_crc = header.header_crc32;
  {
    static uint8_t tmp[BLOCK_MAX_SECTOR_SIZE];

    memcpy(tmp, lba1, header.header_size);
    tmp[16] = 0;
    tmp[17] = 0;
    tmp[18] = 0;
    tmp[19] = 0;
    computed_crc = crc32(tmp, header.header_size);
  }
  if (computed_crc != stored_crc) {
    printk("atto: gpt bad header crc on %s\n", device->name);
    return false;
  }

  entries_bytes = (uint64_t)header.num_partition_entries *
                  (uint64_t)header.size_of_partition_entry;
  if (entries_bytes / header.size_of_partition_entry !=
      header.num_partition_entries)
    return false;

  sectors_needed =
      (entries_bytes + device->sector_size - 1) / device->sector_size;
  if (header.partition_entry_lba >= device->sectors ||
      sectors_needed > device->sectors - header.partition_entry_lba) {
    printk("atto: gpt entries outside device %s\n", device->name);
    return false;
  }

  /* Validate entry array CRC. */
  {
    static uint8_t crc_buf[BLOCK_MAX_SECTOR_SIZE];
    uint64_t bytes_left = entries_bytes;
    uint32_t crc = 0xFFFFFFFFU;

    for (sector_index = 0; sector_index < sectors_needed; sector_index++) {
      size_t chunk = device->sector_size;
      size_t i;

      if (!read_sector(device, header.partition_entry_lba + sector_index,
                       crc_buf, sizeof(crc_buf)))
        return false;
      if (bytes_left < chunk)
        chunk = (size_t)bytes_left;
      for (i = 0; i < chunk; i++) {
        uint32_t value = (crc ^ crc_buf[i]) & 0xFFU;
        uint32_t bit;

        for (bit = 0; bit < 8; bit++) {
          uint32_t mask = (uint32_t)-(int32_t)(value & 1U);
          value = (value >> 1) ^ (0xedb88320U & mask);
        }
        crc = (crc >> 8) ^ value;
      }
      bytes_left -= chunk;
    }
    computed_crc = ~crc;
  }

  if (computed_crc != header.partition_entry_array_crc32) {
    printk("atto: gpt bad entry crc on %s\n", device->name);
    return false;
  }

  for (entry_index = 0; entry_index < header.num_partition_entries;
       entry_index++) {
    uint64_t entry_offset =
        (uint64_t)entry_index * header.size_of_partition_entry;
    uint64_t entry_lba =
        header.partition_entry_lba + (entry_offset / device->sector_size);
    size_t entry_off = (size_t)(entry_offset % device->sector_size);
    const uint8_t *entry;
    uint64_t first_lba;
    uint64_t last_lba;
    uint64_t part_sectors;
    uint8_t entry_copy[BLOCK_SECTOR_SIZE];

    if (!read_sector(device, entry_lba, sector_buf, sizeof(sector_buf)))
      return false;

    if (entry_off + header.size_of_partition_entry <= device->sector_size) {
      entry = sector_buf + entry_off;
    } else {
      static uint8_t next_sector[BLOCK_MAX_SECTOR_SIZE];
      size_t first_part = device->sector_size - entry_off;
      size_t second_part = header.size_of_partition_entry - first_part;

      if (header.size_of_partition_entry > sizeof(entry_copy))
        continue;
      memcpy(entry_copy, sector_buf + entry_off, first_part);
      if (!read_sector(device, entry_lba + 1, next_sector, sizeof(next_sector)))
        return false;
      memcpy(entry_copy + first_part, next_sector, second_part);
      entry = entry_copy;
    }

    if (guid_is_zero(entry))
      continue;

    first_lba = read_le64(entry + 32);
    last_lba = read_le64(entry + 40);
    if (last_lba < first_lba)
      continue;
    if (first_lba < header.first_usable_lba ||
        last_lba > header.last_usable_lba)
      continue;
    if (first_lba >= device->sectors || last_lba >= device->sectors)
      continue;

    part_sectors = (last_lba - first_lba) + 1;
    register_partition(device, first_lba, part_sectors, part_index);
    part_index++;
  }

  return true;
}

static bool has_protective_mbr(const uint8_t *sector) {
  uint32_t index;

  for (index = 0; index < MBR_PARTITION_COUNT; index++) {
    const uint8_t *entry =
        sector + MBR_PARTITION_OFFSET + index * MBR_PARTITION_SIZE;
    uint8_t type = entry[4];

    if (type == MBR_TYPE_PROTECTIVE)
      return true;
  }

  return false;
}

static bool has_mbr_signature(const uint8_t *sector) {
  return read_le16(sector + 510) == MBR_SIGNATURE;
}

static void partition_scan_device(struct block_device *device) {
  static uint8_t sector0[BLOCK_MAX_SECTOR_SIZE];
  static uint8_t sector1[BLOCK_MAX_SECTOR_SIZE];
  bool protective = false;
  bool gpt_present = false;

  if (device == NULL || device->is_partition)
    return;
  if (device->sector_size < BLOCK_SECTOR_SIZE ||
      device->sector_size > BLOCK_MAX_SECTOR_SIZE)
    return;
  if (device->sectors < 2)
    return;

  if (!read_sector(device, 0, sector0, sizeof(sector0)))
    return;

  if (read_sector(device, 1, sector1, sizeof(sector1))) {
    if (memcmp(sector1, GPT_SIGNATURE, GPT_SIGNATURE_LEN) == 0)
      gpt_present = true;
  }

  if (has_mbr_signature(sector0)) {
    protective = has_protective_mbr(sector0);
    if (protective || gpt_present) {
      if (gpt_present && parse_gpt(device, sector1))
        return;
      if (protective && !gpt_present) {
        /*
         * Protective MBR but LBA1 was unreadable or not GPT; try reading
         * again as GPT only if signature present was missed.
         */
        return;
      }
      /*
       * GPT signature present but parse failed: do not fall back to MBR
       * partitions blindly.
       */
      if (gpt_present)
        return;
    }

    parse_mbr_entries(device, sector0);
    return;
  }

  /* No MBR signature; accept GPT only if signature is present at LBA1. */
  if (gpt_present)
    (void)parse_gpt(device, sector1);
}

void partition_scan_all(void) {
  struct block_device *snapshot[PARTITION_MAX_DEVICES];
  size_t count = 0;
  struct block_device *device;

  for (device = block_first(); device != NULL; device = block_next(device)) {
    if (device->is_partition)
      continue;
    if (count < PARTITION_MAX_DEVICES)
      snapshot[count++] = device;
  }

  for (size_t index = 0; index < count; index++)
    partition_scan_device(snapshot[index]);
}
