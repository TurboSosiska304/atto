/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/block.h>
#include <atto/errno.h>
#include <atto/fat32.h>
#include <atto/fs.h>
#include <atto/page_cache.h>
#include <atto/phys.h>
#include <atto/printk.h>
#include <atto/slab.h>
#include <atto/string.h>
#include <atto/time.h>
#include <atto/vfs.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define FAT32_EOC 0x0FFFFFF8U
#define FAT32_BAD 0x0FFFFFF7U
#define FAT32_FREE 0x00000000U
#define FAT32_MAX_CHAIN 0x40000U

#define FAT_ATTR_READ_ONLY 0x01U
#define FAT_ATTR_HIDDEN 0x02U
#define FAT_ATTR_SYSTEM 0x04U
#define FAT_ATTR_VOLUME_ID 0x08U
#define FAT_ATTR_DIRECTORY 0x10U
#define FAT_ATTR_ARCHIVE 0x20U
#define FAT_ATTR_LFN 0x0FU

#define FAT_DIR_ENTRY_SIZE 32U

struct fat32_bpb {
  uint16_t bytes_per_sector;
  uint8_t sectors_per_cluster;
  uint16_t reserved_sectors;
  uint8_t fat_count;
  uint32_t sectors_per_fat;
  uint32_t root_cluster;
  uint16_t fsinfo_sector;
  uint16_t backup_boot_sector;
  uint32_t total_sectors;
  uint32_t fat_start_sector;
  uint32_t data_start_sector;
  uint32_t cluster_count;
};

struct fat32_fs {
  struct block_device *device;
  struct fat32_bpb bpb;
  uint32_t bytes_per_cluster;
  uint32_t free_clusters;
  uint32_t next_free;
  bool fsinfo_dirty;
  bool dirty;
};

struct fat32_node {
  struct fat32_fs *fs;
  uint32_t dir_cluster;
  uint32_t dir_offset;
  uint32_t start_cluster;
  uint32_t size;
  uint8_t attr;
  bool is_root;
  struct vfs_node *vnode;
  struct fat32_node *next;
  struct page_cache_readahead ra;
};

struct fat_dirent {
  char name[256];
  char short_name[11];
  uint8_t attr;
  uint32_t first_cluster;
  uint32_t size;
  uint32_t dir_cluster;
  uint32_t dir_offset;
  uint32_t entry_count;
  uint16_t write_time;
  uint16_t write_date;
  uint16_t create_time;
  uint16_t create_date;
  uint16_t adate;
};

static struct fat32_node *node_cache;
static const struct vfs_ops fat32_ops;

static uint16_t rd_le16(const void *p) {
  const uint8_t *b = (const uint8_t *)p;

  return (uint16_t)b[0] | ((uint16_t)b[1] << 8);
}

static uint32_t rd_le32(const void *p) {
  const uint8_t *b = (const uint8_t *)p;

  return (uint32_t)b[0] | ((uint32_t)b[1] << 8) | ((uint32_t)b[2] << 16) |
         ((uint32_t)b[3] << 24);
}

static void wr_le16(void *p, uint16_t value) {
  uint8_t *b = (uint8_t *)p;

  b[0] = (uint8_t)(value & 0xFFU);
  b[1] = (uint8_t)((value >> 8) & 0xFFU);
}

static void wr_le32(void *p, uint32_t value) {
  uint8_t *b = (uint8_t *)p;

  b[0] = (uint8_t)(value & 0xFFU);
  b[1] = (uint8_t)((value >> 8) & 0xFFU);
  b[2] = (uint8_t)((value >> 16) & 0xFFU);
  b[3] = (uint8_t)((value >> 24) & 0xFFU);
}

static int fat32_read_bytes(struct fat32_fs *fs, uint64_t offset, void *buffer,
                            size_t size) {
  return block_read_bytes(fs->device, offset, buffer, size);
}

static int fat32_write_bytes(struct fat32_fs *fs, uint64_t offset,
                             const void *buffer, size_t size) {
  return block_write_bytes(fs->device, offset, buffer, size);
}

static bool fat32_valid_cluster(const struct fat32_fs *fs, uint32_t cluster) {
  return cluster >= 2 && cluster < (fs->bpb.cluster_count + 2);
}

static uint64_t fat32_cluster_offset(const struct fat32_fs *fs,
                                     uint32_t cluster) {
  return (uint64_t)(fs->bpb.data_start_sector +
                    (cluster - 2) * fs->bpb.sectors_per_cluster) *
         fs->bpb.bytes_per_sector;
}

static int fat32_read_fat(struct fat32_fs *fs, uint32_t cluster,
                          uint32_t *value) {
  uint64_t offset;
  uint32_t raw = 0;
  int result;

  if (cluster >= fs->bpb.cluster_count + 2)
    return -EINVAL;

  offset = (uint64_t)fs->bpb.fat_start_sector * fs->bpb.bytes_per_sector +
           (uint64_t)cluster * 4U;
  result = fat32_read_bytes(fs, offset, &raw, sizeof(raw));
  if (result < 0)
    return result;
  *value = rd_le32(&raw) & 0x0FFFFFFFU;
  return 0;
}

static int fat32_write_fat(struct fat32_fs *fs, uint32_t cluster,
                           uint32_t value) {
  uint32_t raw;
  uint8_t fat_index;
  int result;

  if (cluster >= fs->bpb.cluster_count + 2)
    return -EINVAL;

  value &= 0x0FFFFFFFU;
  for (fat_index = 0; fat_index < fs->bpb.fat_count; fat_index++) {
    uint64_t offset = (uint64_t)(fs->bpb.fat_start_sector +
                                 fat_index * fs->bpb.sectors_per_fat) *
                          fs->bpb.bytes_per_sector +
                      (uint64_t)cluster * 4U;
    result = fat32_read_bytes(fs, offset, &raw, sizeof(raw));
    if (result < 0)
      return result;
    raw = rd_le32(&raw);
    raw = (raw & 0xF0000000U) | value;
    wr_le32(&raw, raw);
    result = fat32_write_bytes(fs, offset, &raw, sizeof(raw));
    if (result < 0)
      return result;
  }
  fs->dirty = true;
  return 0;
}

static int fat32_read_cluster(struct fat32_fs *fs, uint32_t cluster,
                              void *buffer) {
  uint64_t offset;
  int result;

  if (!fat32_valid_cluster(fs, cluster))
    return -EINVAL;
  offset = fat32_cluster_offset(fs, cluster);
  result = fat32_read_bytes(fs, offset, buffer, fs->bytes_per_cluster);
  if (result < 0)
    return result;
  if ((uint32_t)result != fs->bytes_per_cluster)
    return -EIO;
  return 0;
}

static int fat32_write_cluster(struct fat32_fs *fs, uint32_t cluster,
                               const void *buffer) {
  uint64_t offset;
  int result;

  if (!fat32_valid_cluster(fs, cluster))
    return -EINVAL;
  offset = fat32_cluster_offset(fs, cluster);
  result = fat32_write_bytes(fs, offset, buffer, fs->bytes_per_cluster);
  if (result < 0)
    return result;
  if ((uint32_t)result != fs->bytes_per_cluster)
    return -EIO;
  return 0;
}

static int fat32_zero_cluster(struct fat32_fs *fs, uint32_t cluster) {
  uint8_t *buf = kmalloc(fs->bytes_per_cluster);
  int result;

  if (buf == NULL)
    return -ENOMEM;
  memset(buf, 0, fs->bytes_per_cluster);
  result = fat32_write_cluster(fs, cluster, buf);
  kfree(buf);
  return result;
}

static int fat32_write_fsinfo(struct fat32_fs *fs) {
  uint8_t sector[512];
  uint64_t offset;
  int result;

  /*
   * Only rewrite FSInfo after this mount changed the allocation state.
   * vfs_sync() calls every mounted filesystem at shutdown; writing the
   * cached free count unconditionally would clobber changes made by a
   * userland tool that writes the block device directly (for example
   * fsck_msdosfs while the kernel still has the image mounted).
   */
  if (!fs->fsinfo_dirty)
    return 0;
  if (fs->bpb.fsinfo_sector == 0 || fs->bpb.fsinfo_sector == 0xFFFFU)
    return 0;
  if (fs->bpb.bytes_per_sector != 512)
    return 0;

  offset = (uint64_t)fs->bpb.fsinfo_sector * fs->bpb.bytes_per_sector;
  result = fat32_read_bytes(fs, offset, sector, sizeof(sector));
  if (result < 0)
    return result;

  wr_le32(sector + 0, 0x41615252U);
  wr_le32(sector + 484, 0x61417272U);
  wr_le32(sector + 488, fs->free_clusters);
  wr_le32(sector + 492, fs->next_free);
  wr_le32(sector + 508, 0xAA550000U);

  result = fat32_write_bytes(fs, offset, sector, sizeof(sector));
  if (result < 0)
    return result;
  fs->fsinfo_dirty = false;
  return 0;
}

static int fat32_count_free_clusters(struct fat32_fs *fs) {
  uint32_t cluster;
  uint32_t free_count = 0;
  uint32_t first_free = 2;

  for (cluster = 2; cluster < fs->bpb.cluster_count + 2; cluster++) {
    uint32_t value = 0;
    int result = fat32_read_fat(fs, cluster, &value);

    if (result < 0)
      return result;
    if (value == FAT32_FREE) {
      if (free_count == 0)
        first_free = cluster;
      free_count++;
    }
  }
  fs->free_clusters = free_count;
  fs->next_free = first_free;
  return 0;
}

static int fat32_alloc_cluster(struct fat32_fs *fs, uint32_t *out_cluster) {
  uint32_t start;
  uint32_t cluster;
  uint32_t total = fs->bpb.cluster_count;

  if (total == 0)
    return -ENOSPC;

  start = fs->next_free;
  if (start < 2 || start >= total + 2)
    start = 2;

  for (cluster = start; cluster < total + 2; cluster++) {
    uint32_t value = 0;
    int result = fat32_read_fat(fs, cluster, &value);

    if (result < 0)
      return result;
    if (value == FAT32_FREE) {
      result = fat32_write_fat(fs, cluster, 0x0FFFFFFFU);
      if (result < 0)
        return result;
      result = fat32_zero_cluster(fs, cluster);
      if (result < 0)
        return result;
      if (fs->free_clusters > 0)
        fs->free_clusters--;
      fs->next_free = cluster + 1;
      fs->fsinfo_dirty = true;
      *out_cluster = cluster;
      return 0;
    }
  }

  for (cluster = 2; cluster < start; cluster++) {
    uint32_t value = 0;
    int result = fat32_read_fat(fs, cluster, &value);

    if (result < 0)
      return result;
    if (value == FAT32_FREE) {
      result = fat32_write_fat(fs, cluster, 0x0FFFFFFFU);
      if (result < 0)
        return result;
      result = fat32_zero_cluster(fs, cluster);
      if (result < 0)
        return result;
      if (fs->free_clusters > 0)
        fs->free_clusters--;
      fs->next_free = cluster + 1;
      fs->fsinfo_dirty = true;
      *out_cluster = cluster;
      return 0;
    }
  }

  return -ENOSPC;
}

static int fat32_free_chain(struct fat32_fs *fs, uint32_t start) {
  uint32_t cluster = start;
  uint32_t steps = 0;

  while (fat32_valid_cluster(fs, cluster)) {
    uint32_t next = 0;
    int result = fat32_read_fat(fs, cluster, &next);

    if (result < 0)
      return result;
    if (next == FAT32_FREE)
      return -EIO;
    result = fat32_write_fat(fs, cluster, FAT32_FREE);
    if (result < 0)
      return result;
    fs->free_clusters++;
    fs->fsinfo_dirty = true;
    if (next >= FAT32_EOC)
      return 0;
    if (!fat32_valid_cluster(fs, next))
      return -EIO;
    cluster = next;
    if (++steps > FAT32_MAX_CHAIN)
      return -EIO;
  }
  return 0;
}

static int fat32_get_nth_cluster(struct fat32_fs *fs, uint32_t start,
                                 uint32_t n, uint32_t *out_cluster) {
  uint32_t cluster = start;
  uint32_t i;

  *out_cluster = 0;
  if (start == 0)
    return -EINVAL;

  for (i = 0; i < n; i++) {
    uint32_t next = 0;
    int result = fat32_read_fat(fs, cluster, &next);

    if (result < 0)
      return result;
    if (next >= FAT32_EOC)
      return -ENOENT;
    if (!fat32_valid_cluster(fs, next))
      return -EIO;
    cluster = next;
    if (i > FAT32_MAX_CHAIN)
      return -EIO;
  }

  *out_cluster = cluster;
  return 0;
}

static int fat32_ensure_cluster(struct fat32_fs *fs, uint32_t *start,
                                uint32_t n, uint32_t *out_cluster) {
  uint32_t cluster;
  uint32_t i;
  int result;

  *out_cluster = 0;
  if (*start == 0) {
    result = fat32_alloc_cluster(fs, start);
    if (result < 0)
      return result;
  }
  cluster = *start;

  for (i = 0; i < n; i++) {
    uint32_t next = 0;

    result = fat32_read_fat(fs, cluster, &next);
    if (result < 0)
      return result;
    if (next >= FAT32_EOC) {
      result = fat32_alloc_cluster(fs, &next);
      if (result < 0)
        return result;
      result = fat32_write_fat(fs, cluster, next);
      if (result < 0)
        return result;
      result = fat32_write_fat(fs, next, 0x0FFFFFFFU);
      if (result < 0)
        return result;
    } else if (!fat32_valid_cluster(fs, next)) {
      return -EIO;
    }
    cluster = next;
    if (i > FAT32_MAX_CHAIN)
      return -EIO;
  }

  *out_cluster = cluster;
  return 0;
}

static void fat_strlcpy(char *dst, const char *src, size_t size) {
  size_t i = 0;

  if (size == 0)
    return;
  while (src[i] != '\0' && i + 1 < size) {
    dst[i] = src[i];
    i++;
  }
  dst[i] = '\0';
}

static char fat_ascii_upper(char c) {
  if (c >= 'a' && c <= 'z')
    return (char)(c - 'a' + 'A');
  return c;
}

static bool fat_name_eq(const char *a, const char *b) {
  size_t i = 0;

  while (a[i] != '\0' && b[i] != '\0') {
    if (fat_ascii_upper(a[i]) != fat_ascii_upper(b[i]))
      return false;
    i++;
  }
  return a[i] == '\0' && b[i] == '\0';
}

static bool fat_char_bad(char c) {
  unsigned char uc = (unsigned char)c;

  if (uc < 0x20)
    return true;
  switch (c) {
  case '"':
  case '*':
  case '+':
  case ',':
  case '/':
  case ':':
  case ';':
  case '<':
  case '=':
  case '>':
  case '?':
  case '[':
  case '\\':
  case ']':
  case '|':
    return true;
  default:
    return false;
  }
}

static bool fat_is_short_char(char c) {
  if (c >= 'a' && c <= 'z')
    return true;
  if (c >= 'A' && c <= 'Z')
    return true;
  if (c >= '0' && c <= '9')
    return true;
  switch (c) {
  case '$':
  case '%':
  case '\'':
  case '-':
  case '_':
  case '@':
  case '~':
  case '`':
  case '!':
  case '(':
  case ')':
  case '{':
  case '}':
  case '^':
  case '#':
  case '&':
    return true;
  default:
    return false;
  }
}

static uint8_t fat_lfn_checksum(const uint8_t short_name[11]) {
  uint8_t sum = 0;
  uint8_t i;

  for (i = 0; i < 11; i++)
    sum = (uint8_t)(((sum & 1U) ? 0x80U : 0U) + (sum >> 1) + short_name[i]);
  return sum;
}

static void fat_short_name_copy(char out[13], const uint8_t raw[11]) {
  size_t pos = 0;
  int i;
  int end = 7;

  while (end >= 0 && raw[end] == ' ')
    end--;
  for (i = 0; i <= end; i++)
    out[pos++] = (char)raw[i];

  end = 10;
  while (end >= 8 && raw[end] == ' ')
    end--;
  if (end >= 8) {
    out[pos++] = '.';
    for (i = 8; i <= end; i++)
      out[pos++] = (char)raw[i];
  }
  out[pos] = '\0';
}

static void fat_lfn_extract(const uint8_t *entry, char *buf) {
  static const uint8_t off[13] = {1,  3,  5,  7,  9,  14, 16,
                                  18, 20, 22, 24, 28, 30};
  uint8_t i;

  for (i = 0; i < 13; i++) {
    uint16_t ch = rd_le16(entry + off[i]);

    if (ch == 0x0000 || ch == 0xFFFFU) {
      buf[i] = '\0';
      return;
    }
    if (ch < 0x20 || ch > 0x7EU)
      buf[i] = '?';
    else
      buf[i] = (char)ch;
  }
}

static bool fat_name_is_valid(const char *name) {
  size_t len = strlen(name);
  size_t i;

  if (len == 0 || len > 255)
    return false;
  if (strcmp(name, ".") == 0 || strcmp(name, "..") == 0)
    return false;
  for (i = 0; i < len; i++) {
    if (fat_char_bad(name[i]))
      return false;
  }
  return true;
}

static bool fat_needs_lfn(const char *name) {
  const char *dot = NULL;
  size_t len = strlen(name);
  size_t base_len;
  size_t ext_len = 0;
  size_t i;
  bool mixed = false;
  bool has_lower = false;
  bool has_upper = false;

  for (i = 0; i < len; i++) {
    if (name[i] == '.') {
      if (dot != NULL)
        return true;
      dot = name + i;
    } else if (!fat_is_short_char(name[i])) {
      return true;
    }
    if (name[i] >= 'a' && name[i] <= 'z')
      has_lower = true;
    if (name[i] >= 'A' && name[i] <= 'Z')
      has_upper = true;
  }
  if (has_lower && has_upper)
    mixed = true;
  if (dot == NULL) {
    base_len = len;
  } else {
    base_len = (size_t)(dot - name);
    ext_len = strlen(dot + 1);
    if (base_len == 0)
      return true;
  }
  if (base_len > 8 || ext_len > 3)
    return true;
  if (mixed)
    return true;
  if (len > 12)
    return true;
  return false;
}

static void fat_build_short_base(const char *name, uint8_t out[11],
                                 uint32_t tail) {
  char base[9];
  char ext[4];
  size_t base_len = 0;
  size_t ext_len = 0;
  const char *dot = NULL;
  const char *p;
  size_t i;

  for (i = 0; i < 11; i++)
    out[i] = ' ';
  for (p = name; *p != '\0'; p++) {
    if (*p == '.')
      dot = p;
  }

  for (p = name; *p != '\0' && (dot == NULL || p < dot); p++) {
    char c = *p;

    if (c == ' ' || c == '.')
      continue;
    if (!fat_is_short_char(c))
      c = '_';
    if (base_len < 8)
      base[base_len++] = fat_ascii_upper(c);
  }
  if (base_len == 0)
    base[base_len++] = '_';

  if (dot != NULL) {
    for (p = dot + 1; *p != '\0'; p++) {
      char c = *p;

      if (c == ' ' || c == '.')
        continue;
      if (!fat_is_short_char(c))
        c = '_';
      if (ext_len < 3)
        ext[ext_len++] = fat_ascii_upper(c);
    }
  }

  if (tail > 0) {
    char num[8];
    size_t nlen = 0;
    uint32_t t = tail;

    while (t > 0 && nlen < sizeof(num)) {
      num[nlen++] = (char)('0' + (t % 10U));
      t /= 10U;
    }
    if (nlen == 0)
      num[nlen++] = '0';
    if (base_len > 6)
      base_len = 6;
    base[base_len++] = '~';
    while (nlen > 0 && base_len < 8)
      base[base_len++] = num[--nlen];
  }

  for (i = 0; i < base_len; i++)
    out[i] = (uint8_t)base[i];
  for (i = 0; i < ext_len; i++)
    out[8 + i] = (uint8_t)ext[i];
}

static int fat32_dir_read_entry(struct fat32_fs *fs, uint32_t dir_cluster,
                                uint32_t offset, uint8_t entry[32]) {
  uint32_t cluster_index = offset / fs->bytes_per_cluster;
  uint32_t within = offset % fs->bytes_per_cluster;
  uint32_t cluster = 0;
  uint8_t *buf;
  int result;

  result = fat32_get_nth_cluster(fs, dir_cluster, cluster_index, &cluster);
  if (result < 0)
    return result;

  buf = kmalloc(fs->bytes_per_cluster);
  if (buf == NULL)
    return -ENOMEM;
  result = fat32_read_cluster(fs, cluster, buf);
  if (result < 0) {
    kfree(buf);
    return result;
  }
  memcpy(entry, buf + within, 32);
  kfree(buf);
  return 0;
}

static int fat32_dir_write_entry(struct fat32_fs *fs, uint32_t dir_cluster,
                                 uint32_t offset, const uint8_t entry[32]) {
  uint32_t cluster_index = offset / fs->bytes_per_cluster;
  uint32_t within = offset % fs->bytes_per_cluster;
  uint32_t cluster = 0;
  uint8_t *buf;
  int result;

  result = fat32_get_nth_cluster(fs, dir_cluster, cluster_index, &cluster);
  if (result < 0)
    return result;

  buf = kmalloc(fs->bytes_per_cluster);
  if (buf == NULL)
    return -ENOMEM;
  result = fat32_read_cluster(fs, cluster, buf);
  if (result < 0) {
    kfree(buf);
    return result;
  }
  memcpy(buf + within, entry, 32);
  result = fat32_write_cluster(fs, cluster, buf);
  kfree(buf);
  return result;
}

static int fat32_dir_ensure_offset(struct fat32_fs *fs, uint32_t dir_cluster,
                                   uint32_t offset) {
  uint32_t cluster_index = offset / fs->bytes_per_cluster;
  uint32_t cluster = 0;

  return fat32_ensure_cluster(fs, &dir_cluster, cluster_index, &cluster);
}

static bool fat32_dirent_end(const uint8_t entry[32]) {
  return entry[0] == 0x00;
}

static bool fat32_dirent_free(const uint8_t entry[32]) {
  return entry[0] == 0xE5 || entry[0] == 0x00;
}

static bool fat32_dirent_is_lfn(const uint8_t entry[32]) {
  return (entry[11] & FAT_ATTR_LFN) == FAT_ATTR_LFN;
}

static void fat32_name_from_short(const uint8_t entry[32], char *name) {
  uint8_t raw[11];
  size_t i;

  for (i = 0; i < 11; i++) {
    raw[i] = entry[i];
    if (raw[i] >= 'A' && raw[i] <= 'Z' && (entry[12] & 0x18U) != 0) {
      /* NTCase: bit 0x08 lower base, bit 0x10 lower ext - keep as is for
       * now; we compare case-insensitively anyway. */
    }
  }
  /* Apply NT case bits for nicer names. */
  if ((entry[12] & 0x08U) != 0) {
    for (i = 0; i < 8; i++) {
      if (raw[i] >= 'A' && raw[i] <= 'Z')
        raw[i] = (uint8_t)(raw[i] - 'A' + 'a');
    }
  }
  if ((entry[12] & 0x10U) != 0) {
    for (i = 8; i < 11; i++) {
      if (raw[i] >= 'A' && raw[i] <= 'Z')
        raw[i] = (uint8_t)(raw[i] - 'A' + 'a');
    }
  }
  fat_short_name_copy(name, raw);
}

static uint32_t fat32_entry_cluster(const uint8_t entry[32]) {
  return ((uint32_t)rd_le16(entry + 20) << 16) | (uint32_t)rd_le16(entry + 26);
}

static void fat32_fill_dirent(struct fat_dirent *out, const uint8_t entry[32],
                              const char *name, uint32_t dir_cluster,
                              uint32_t dir_offset, uint32_t entry_count) {
  memset(out, 0, sizeof(*out));
  fat_strlcpy(out->name, name, sizeof(out->name));
  memcpy(out->short_name, entry, 11);
  out->attr = entry[11];
  out->first_cluster = fat32_entry_cluster(entry);
  out->size = rd_le32(entry + 28);
  out->dir_cluster = dir_cluster;
  out->dir_offset = dir_offset;
  out->entry_count = entry_count;
  out->create_time = rd_le16(entry + 14);
  out->create_date = rd_le16(entry + 16);
  out->adate = rd_le16(entry + 18);
  out->write_time = rd_le16(entry + 22);
  out->write_date = rd_le16(entry + 24);
}

static void fat32_lfn_reset(char *lfn, size_t size) {
  if (size > 0)
    lfn[0] = '\0';
}

static void fat32_lfn_store(char *lfn, size_t size, const uint8_t entry[32]) {
  uint8_t seq = (uint8_t)(entry[0] & 0x3FU);
  char part[14];
  size_t pos;
  size_t i;

  if (seq == 0 || seq > 20)
    return;
  for (i = 0; i < 13; i++)
    part[i] = '\0';
  fat_lfn_extract(entry, part);
  pos = (size_t)(seq - 1) * 13U;
  for (i = 0; i < 13 && part[i] != '\0'; i++) {
    if (pos + i + 1 >= size)
      return;
    lfn[pos + i] = part[i];
    lfn[pos + i + 1] = '\0';
  }
}

static int fat32_dir_find(struct fat32_fs *fs, uint32_t dir_cluster,
                          const char *name, struct fat_dirent *out) {
  uint32_t offset = 0;
  uint32_t lfn_start = 0;
  uint32_t lfn_count = 0;
  bool have_lfn = false;
  char lfn[260];
  uint8_t entry[32];

  fat32_lfn_reset(lfn, sizeof(lfn));

  for (;;) {
    int result = fat32_dir_read_entry(fs, dir_cluster, offset, entry);

    if (result < 0)
      return result;
    if (fat32_dirent_end(entry))
      return -ENOENT;

    if (fat32_dirent_free(entry)) {
      have_lfn = false;
      lfn_count = 0;
      fat32_lfn_reset(lfn, sizeof(lfn));
      offset += FAT_DIR_ENTRY_SIZE;
      continue;
    }

    if (fat32_dirent_is_lfn(entry)) {
      if (!have_lfn) {
        have_lfn = true;
        lfn_count = 0;
        lfn_start = offset;
        fat32_lfn_reset(lfn, sizeof(lfn));
      }
      fat32_lfn_store(lfn, sizeof(lfn), entry);
      lfn_count++;
      offset += FAT_DIR_ENTRY_SIZE;
      continue;
    }

    if ((entry[11] & FAT_ATTR_VOLUME_ID) == 0) {
      char short_name[13];
      const char *use_name;

      fat32_name_from_short(entry, short_name);
      use_name = (have_lfn && lfn[0] != '\0') ? lfn : short_name;
      if (fat_name_eq(use_name, name)) {
        uint32_t count = (have_lfn ? lfn_count : 0) + 1;
        uint32_t start = have_lfn ? lfn_start : offset;
        fat32_fill_dirent(out, entry, use_name, dir_cluster, start, count);
        return 0;
      }
    }

    have_lfn = false;
    lfn_count = 0;
    fat32_lfn_reset(lfn, sizeof(lfn));
    offset += FAT_DIR_ENTRY_SIZE;
    if (offset > fs->bytes_per_cluster * FAT32_MAX_CHAIN)
      return -EIO;
  }
}

static int fat32_dir_read_at(struct fat32_fs *fs, uint32_t dir_cluster,
                             uint64_t index, struct fat_dirent *out) {
  uint32_t offset = 0;
  uint64_t seen = 0;
  uint32_t lfn_start = 0;
  uint32_t lfn_count = 0;
  bool have_lfn = false;
  char lfn[260];
  uint8_t entry[32];

  fat32_lfn_reset(lfn, sizeof(lfn));

  for (;;) {
    int result = fat32_dir_read_entry(fs, dir_cluster, offset, entry);

    if (result < 0)
      return result;
    if (fat32_dirent_end(entry))
      return -ENOENT;
    if (fat32_dirent_free(entry)) {
      have_lfn = false;
      lfn_count = 0;
      fat32_lfn_reset(lfn, sizeof(lfn));
      offset += FAT_DIR_ENTRY_SIZE;
      continue;
    }
    if (fat32_dirent_is_lfn(entry)) {
      if (!have_lfn) {
        have_lfn = true;
        lfn_count = 0;
        lfn_start = offset;
        fat32_lfn_reset(lfn, sizeof(lfn));
      }
      fat32_lfn_store(lfn, sizeof(lfn), entry);
      lfn_count++;
      offset += FAT_DIR_ENTRY_SIZE;
      continue;
    }

    if ((entry[11] & FAT_ATTR_VOLUME_ID) == 0) {
      char short_name[13];
      const char *use_name;

      fat32_name_from_short(entry, short_name);
      use_name = (have_lfn && lfn[0] != '\0') ? lfn : short_name;
      if (seen == index) {
        uint32_t count = (have_lfn ? lfn_count : 0) + 1;
        uint32_t start = have_lfn ? lfn_start : offset;
        fat32_fill_dirent(out, entry, use_name, dir_cluster, start, count);
        return 0;
      }
      seen++;
    }

    have_lfn = false;
    lfn_count = 0;
    fat32_lfn_reset(lfn, sizeof(lfn));
    offset += FAT_DIR_ENTRY_SIZE;
    if (offset > fs->bytes_per_cluster * FAT32_MAX_CHAIN)
      return -EIO;
  }
}

static int fat32_dir_short_exists(struct fat32_fs *fs, uint32_t dir_cluster,
                                  const uint8_t short_name[11]) {
  uint32_t offset = 0;
  uint8_t entry[32];

  for (;;) {
    int result = fat32_dir_read_entry(fs, dir_cluster, offset, entry);

    if (result < 0)
      return result;
    if (fat32_dirent_end(entry))
      return 0;
    if (!fat32_dirent_free(entry) && !fat32_dirent_is_lfn(entry) &&
        (entry[11] & FAT_ATTR_VOLUME_ID) == 0) {
      if (memcmp(entry, short_name, 11) == 0)
        return 1;
    }
    offset += FAT_DIR_ENTRY_SIZE;
    if (offset > fs->bytes_per_cluster * FAT32_MAX_CHAIN)
      return -EIO;
  }
}

static int fat32_make_unique_short(struct fat32_fs *fs, uint32_t dir_cluster,
                                   const char *name, uint8_t out[11]) {
  uint32_t tail = 0;
  int result;

  for (tail = 0; tail < 100000; tail++) {
    fat_build_short_base(name, out, tail == 0 ? 0 : tail);
    result = fat32_dir_short_exists(fs, dir_cluster, out);
    if (result < 0)
      return result;
    if (result == 0)
      return 0;
  }
  return -ENOSPC;
}

static int fat32_dir_find_free(struct fat32_fs *fs, uint32_t dir_cluster,
                               uint32_t needed, uint32_t *out_offset) {
  uint32_t offset = 0;
  uint32_t run_start = 0;
  uint32_t run = 0;
  uint8_t entry[32];

  for (;;) {
    int result = fat32_dir_read_entry(fs, dir_cluster, offset, entry);

    if (result == -ENOENT || result == -EINVAL) {
      /* Need to extend directory. */
      result = fat32_dir_ensure_offset(
          fs, dir_cluster, offset + (needed - 1) * FAT_DIR_ENTRY_SIZE);
      if (result < 0)
        return result;
      *out_offset = offset;
      return 0;
    }
    if (result < 0)
      return result;

    if (fat32_dirent_free(entry)) {
      if (run == 0)
        run_start = offset;
      run++;
      if (run == needed) {
        *out_offset = run_start;
        return 0;
      }
      if (fat32_dirent_end(entry)) {
        /* End marker means rest is free too; ensure space. */
        result = fat32_dir_ensure_offset(
            fs, dir_cluster, run_start + (needed - 1) * FAT_DIR_ENTRY_SIZE);
        if (result < 0)
          return result;
        *out_offset = run_start;
        return 0;
      }
    } else {
      run = 0;
    }

    offset += FAT_DIR_ENTRY_SIZE;
    if (offset > fs->bytes_per_cluster * FAT32_MAX_CHAIN)
      return -ENOSPC;
  }
}

static void fat32_make_dos_time(uint16_t *out_date, uint16_t *out_time) {
  uint64_t now = time_now();
  uint32_t year = 1980;
  uint32_t month = 1;
  uint32_t day = 1;
  uint32_t hour = 0;
  uint32_t min = 0;
  uint32_t sec = 0;

  if (now != 0) {
    /* time_now() returns unix seconds from RTC. Convert roughly. */
    uint64_t days = now / 86400ULL;
    uint32_t rem = (uint32_t)(now % 86400ULL);
    uint32_t y;

    hour = rem / 3600U;
    min = (rem % 3600U) / 60U;
    sec = rem % 60U;

    /* Days since 1970-01-01 to 1980-01-01 = 3652 days */
    if (days >= 3652ULL)
      days -= 3652ULL;
    else
      days = 0;
    year = 1980;
    while (1) {
      uint32_t diy = 365;

      y = year;
      if ((y % 4U) == 0U && ((y % 100U) != 0U || (y % 400U) == 0U))
        diy = 366;
      if (days < diy)
        break;
      days -= diy;
      year++;
      if (year >= 2107)
        break;
    }
    {
      static const uint16_t mdays[12] = {31, 28, 31, 30, 31, 30,
                                         31, 31, 30, 31, 30, 31};
      uint32_t m;

      for (m = 0; m < 12; m++) {
        uint32_t dim = mdays[m];

        if (m == 1 && (year % 4U) == 0U &&
            ((year % 100U) != 0U || (year % 400U) == 0U))
          dim = 29;
        if (days < dim) {
          month = m + 1;
          day = (uint32_t)days + 1;
          break;
        }
        days -= dim;
      }
    }
  }

  if (year < 1980)
    year = 1980;
  if (year > 2107)
    year = 2107;
  *out_date = (uint16_t)(((year - 1980) << 9) | (month << 5) | day);
  *out_time = (uint16_t)((hour << 11) | (min << 5) | (sec / 2));
}

static int fat32_write_dirent(struct fat32_fs *fs, uint32_t dir_cluster,
                              const char *name, uint8_t attr,
                              uint32_t first_cluster, uint32_t size,
                              struct fat_dirent *out) {
  uint8_t short_name[11];
  uint8_t entry[32];
  uint32_t needed;
  uint32_t offset;
  size_t name_len = strlen(name);
  int result;
  uint16_t date;
  uint16_t timev;
  uint32_t lfn_count = 0;

  result = fat32_make_unique_short(fs, dir_cluster, name, short_name);
  if (result < 0)
    return result;

  if (fat_needs_lfn(name))
    lfn_count = (uint32_t)((name_len + 12) / 13);
  needed = lfn_count + 1;

  result = fat32_dir_find_free(fs, dir_cluster, needed, &offset);
  if (result < 0)
    return result;

  fat32_make_dos_time(&date, &timev);

  /* Write LFN entries */
  if (lfn_count > 0) {
    uint32_t seq;
    uint8_t checksum = fat_lfn_checksum(short_name);

    for (seq = lfn_count; seq >= 1; seq--) {
      size_t i;
      size_t char_index = (size_t)(seq - 1) * 13U;
      static const uint8_t off[13] = {1,  3,  5,  7,  9,  14, 16,
                                      18, 20, 22, 24, 28, 30};

      memset(entry, 0xFF, sizeof(entry));
      entry[0] = (uint8_t)seq;
      if (seq == lfn_count)
        entry[0] |= 0x40U;
      entry[11] = FAT_ATTR_LFN;
      entry[12] = 0;
      entry[13] = checksum;
      entry[26] = 0;
      entry[27] = 0;

      for (i = 0; i < 13; i++) {
        uint16_t ch = 0xFFFFU;
        size_t idx = char_index + i;

        if (idx < name_len)
          ch = (uint8_t)name[idx];
        else if (idx == name_len)
          ch = 0x0000;
        else
          ch = 0xFFFFU;
        wr_le16(entry + off[i], ch);
      }
      /* first cluster field in LFN must be zero */
      entry[26] = 0;
      entry[27] = 0;

      result = fat32_dir_write_entry(fs, dir_cluster,
                                     offset + (lfn_count - seq) * 32, entry);
      if (result < 0)
        return result;
    }
  }

  memset(entry, 0, sizeof(entry));
  memcpy(entry, short_name, 11);
  entry[11] = attr;
  {
    uint8_t ntcase = 0;
    bool base_has_lower = false;
    bool base_has_upper = false;
    bool ext_has_lower = false;
    bool ext_has_upper = false;
    const char *dot = NULL;
    const char *p;

    for (p = name; *p != '\0'; p++) {
      if (*p == '.')
        dot = p;
    }
    for (p = name; *p != '\0' && (dot == NULL || p < dot); p++) {
      if (*p >= 'a' && *p <= 'z')
        base_has_lower = true;
      if (*p >= 'A' && *p <= 'Z')
        base_has_upper = true;
    }
    if (dot != NULL) {
      for (p = dot + 1; *p != '\0'; p++) {
        if (*p >= 'a' && *p <= 'z')
          ext_has_lower = true;
        if (*p >= 'A' && *p <= 'Z')
          ext_has_upper = true;
      }
    }
    if (base_has_lower && !base_has_upper)
      ntcase |= 0x08;
    if (ext_has_lower && !ext_has_upper)
      ntcase |= 0x10;
    entry[12] = ntcase;
  }
  wr_le16(entry + 14, timev);
  wr_le16(entry + 16, date);
  wr_le16(entry + 18, date);
  wr_le16(entry + 20, (uint16_t)((first_cluster >> 16) & 0xFFFFU));
  wr_le16(entry + 22, timev);
  wr_le16(entry + 24, date);
  wr_le16(entry + 26, (uint16_t)(first_cluster & 0xFFFFU));
  wr_le32(entry + 28, size);
  result =
      fat32_dir_write_entry(fs, dir_cluster, offset + lfn_count * 32, entry);
  if (result < 0)
    return result;

  /* If we consumed the end marker, write a new end marker after (best effort)
   */
  {
    uint8_t next[32];
    uint32_t end_off = offset + (lfn_count + 1) * 32;
    int r = fat32_dir_read_entry(fs, dir_cluster, end_off, next);

    if (r == 0 && !fat32_dirent_end(next) && !fat32_dirent_free(next)) {
      /* occupied, nothing to do */
    } else if (r < 0) {
      /* may be past end of chain; try to make it */
      (void)fat32_dir_ensure_offset(fs, dir_cluster, end_off);
    }
  }

  if (out != NULL) {
    fat32_fill_dirent(out, entry, name, dir_cluster, offset, lfn_count + 1);
  }
  return 0;
}

static int fat32_dir_mark_removed(struct fat32_fs *fs,
                                  const struct fat_dirent *de) {
  uint32_t i;

  for (i = 0; i < de->entry_count; i++) {
    uint8_t entry[32];
    uint32_t off = de->dir_offset + i * 32;
    int result = fat32_dir_read_entry(fs, de->dir_cluster, off, entry);

    if (result < 0)
      return result;
    entry[0] = 0xE5;
    result = fat32_dir_write_entry(fs, de->dir_cluster, off, entry);
    if (result < 0)
      return result;
  }
  return 0;
}

static struct fat32_node *fat32_cache_find(struct fat32_fs *fs,
                                           uint32_t dir_cluster,
                                           uint32_t dir_offset, bool is_root) {
  struct fat32_node *node;

  for (node = node_cache; node != NULL; node = node->next) {
    if (node->fs != fs)
      continue;
    if (is_root) {
      if (node->is_root)
        return node;
      continue;
    }
    if (!node->is_root && node->dir_cluster == dir_cluster &&
        node->dir_offset == dir_offset)
      return node;
  }
  return NULL;
}

static void fat32_cache_remove(struct fat32_fs *fs, uint32_t dir_cluster,
                               uint32_t dir_offset) {
  struct fat32_node **link = &node_cache;

  while (*link != NULL) {
    struct fat32_node *node = *link;

    if (node->fs == fs && !node->is_root && node->dir_cluster == dir_cluster &&
        node->dir_offset == dir_offset) {
      *link = node->next;
      kfree(node);
      return;
    }
    link = &node->next;
  }
}

static struct vfs_node *fat32_make_vnode(struct fat32_fs *fs,
                                         const struct fat_dirent *de,
                                         bool is_root) {
  struct fat32_node *cached;
  struct fat32_node *fn;
  struct vfs_node *node;
  enum vfs_type type;
  uint32_t dir_offset = de ? (de->dir_offset + (de->entry_count - 1) * 32) : 0;
  uint32_t dir_cluster = de ? de->dir_cluster : 0;

  cached = fat32_cache_find(fs, dir_cluster, dir_offset, is_root);
  if (cached != NULL && cached->vnode != NULL) {
    node = cached->vnode;
    node->size = de ? de->size : 0;
    node->type = is_root
                     ? VFS_DIR
                     : ((de->attr & FAT_ATTR_DIRECTORY) ? VFS_DIR : VFS_FILE);
    cached->size = node->size;
    cached->start_cluster = de ? de->first_cluster : fs->bpb.root_cluster;
    cached->attr = de ? de->attr : FAT_ATTR_DIRECTORY;
    return node;
  }

  type = is_root ? VFS_DIR
                 : ((de->attr & FAT_ATTR_DIRECTORY) ? VFS_DIR : VFS_FILE);
  node = vfs_alloc_node(type, &fat32_ops, NULL);
  if (node == NULL)
    return NULL;

  fn = kmalloc(sizeof(*fn));
  if (fn == NULL) {
    kfree(node);
    return NULL;
  }
  memset(fn, 0, sizeof(*fn));
  fn->fs = fs;
  fn->is_root = is_root;
  fn->dir_cluster = dir_cluster;
  fn->dir_offset = dir_offset;
  fn->start_cluster = is_root ? fs->bpb.root_cluster : de->first_cluster;
  fn->size = is_root ? 0 : de->size;
  fn->attr = is_root ? FAT_ATTR_DIRECTORY : de->attr;
  fn->vnode = node;
  fn->next = node_cache;
  node_cache = fn;

  if (is_root) {
    node->name[0] = '/';
    node->name[1] = '\0';
  } else {
    fat_strlcpy(node->name, de->name, sizeof(node->name));
  }
  node->size = fn->size;
  node->mode = type == VFS_DIR ? 0755 : 0644;
  node->private_data = fn;
  return node;
}

static struct fat32_node *fat32_node_of(struct vfs_node *node) {
  if (node == NULL)
    return NULL;
  return (struct fat32_node *)node->private_data;
}

static int fat32_sync_node(struct fat32_node *fn) {
  uint8_t entry[32];
  int result;

  if (fn == NULL || fn->is_root)
    return 0;

  result = fat32_dir_read_entry(fn->fs, fn->dir_cluster, fn->dir_offset, entry);
  if (result < 0)
    return result;

  wr_le16(entry + 20, (uint16_t)((fn->start_cluster >> 16) & 0xFFFFU));
  wr_le16(entry + 26, (uint16_t)(fn->start_cluster & 0xFFFFU));
  wr_le32(entry + 28, fn->size);
  {
    uint16_t d;
    uint16_t t;

    fat32_make_dos_time(&d, &t);
    wr_le16(entry + 22, t);
    wr_le16(entry + 24, d);
    wr_le16(entry + 18, d);
  }
  return fat32_dir_write_entry(fn->fs, fn->dir_cluster, fn->dir_offset, entry);
}

static int fat32_file_read(struct fat32_node *fn, void *buffer, size_t size,
                           size_t offset) {
  struct fat32_fs *fs = fn->fs;
  uint8_t *out = (uint8_t *)buffer;
  size_t remaining;
  size_t copied = 0;

  if (offset >= fn->size || size == 0)
    return 0;
  if (size > fn->size - offset)
    size = fn->size - offset;
  if (fn->start_cluster == 0)
    return 0;

  remaining = size;
  while (remaining > 0) {
    uint32_t cluster_index = (uint32_t)(offset / fs->bytes_per_cluster);
    uint32_t within = (uint32_t)(offset % fs->bytes_per_cluster);
    uint32_t cluster = 0;
    uint8_t *buf;
    size_t chunk;
    int result =
        fat32_get_nth_cluster(fs, fn->start_cluster, cluster_index, &cluster);

    if (result < 0)
      return result;
    buf = kmalloc(fs->bytes_per_cluster);
    if (buf == NULL)
      return -ENOMEM;
    result = fat32_read_cluster(fs, cluster, buf);
    if (result < 0) {
      kfree(buf);
      return result;
    }
    chunk = fs->bytes_per_cluster - within;
    if (chunk > remaining)
      chunk = remaining;
    memcpy(out + copied, buf + within, chunk);
    kfree(buf);
    copied += chunk;
    offset += chunk;
    remaining -= chunk;
  }
  return (int)copied;
}

static int fat32_cache_load(void *context, const void *owner, uint64_t index,
                            void *page) {
  struct fat32_node *fn = context;
  int result;

  (void)owner;
  result = fat32_file_read(fn, page, ATTO_PAGE_SIZE, index * ATTO_PAGE_SIZE);
  return result < 0 ? result : 0;
}

static int fat32_read_op(struct vfs_node *node, void *buffer, size_t size,
                         size_t offset) {
  struct fat32_node *fn = fat32_node_of(node);
  struct page_cache *cache;
  size_t done = 0;

  if (fn == NULL)
    return -EINVAL;
  if (offset >= fn->size || size == 0)
    return 0;
  if (size > fn->size - offset)
    size = fn->size - offset;

  cache = page_cache_kernel();
  if (cache == NULL)
    return fat32_file_read(fn, buffer, size, offset);

  while (done < size) {
    size_t file_offset = offset + done;
    uint64_t page_index = file_offset / ATTO_PAGE_SIZE;
    size_t in_page = file_offset % ATTO_PAGE_SIZE;
    size_t chunk = ATTO_PAGE_SIZE - in_page;
    struct page_cache_page *page;
    const uint8_t *data;

    if (chunk > size - done)
      chunk = size - done;

    {
      int error = 0;

      page = page_cache_get_page(cache, node, page_index, fat32_cache_load, fn,
                                 &error);
      if (page == NULL)
        return done > 0 ? (int)done : error;
    }

    data = page_cache_map(cache, page);
    if (data == NULL) {
      page_cache_put(cache, page);
      return done > 0 ? (int)done : -EIO;
    }
    memcpy((uint8_t *)buffer + done, data + in_page, chunk);
    page_cache_put(cache, page);
    done += chunk;

    page_cache_readahead(cache, node, page_index,
                         ((uint64_t)fn->size + ATTO_PAGE_SIZE - 1) /
                             ATTO_PAGE_SIZE,
                         &fn->ra, fat32_cache_load, fn);
  }
  return (int)done;
}

static int fat32_write_op(struct vfs_node *node, const void *buffer,
                          size_t size, size_t offset) {
  struct fat32_node *fn = fat32_node_of(node);
  struct fat32_fs *fs;
  struct page_cache *cache;
  size_t done = 0;
  uint64_t end;

  if (fn == NULL)
    return -EINVAL;
  if (node->type != VFS_FILE)
    return -EISDIR;
  if (size == 0)
    return 0;
  fs = fn->fs;
  end = (uint64_t)offset + (uint64_t)size;
  if (end > 0xFFFFFFFFULL)
    return -EINVAL;

  cache = page_cache_kernel();

  /* Ensure clusters exist for the full write range. */
  {
    size_t remaining = size;
    size_t off = offset;

    while (remaining > 0) {
      uint32_t cluster_index = (uint32_t)(off / fs->bytes_per_cluster);
      uint32_t within = (uint32_t)(off % fs->bytes_per_cluster);
      uint32_t cluster = 0;
      size_t chunk = fs->bytes_per_cluster - within;
      int result =
          fat32_ensure_cluster(fs, &fn->start_cluster, cluster_index, &cluster);

      if (result < 0)
        return result;
      if (chunk > remaining)
        chunk = remaining;
      off += chunk;
      remaining -= chunk;
    }
  }

  if (cache == NULL) {
    /* Fallback: original write-through path. */
    const uint8_t *in = (const uint8_t *)buffer;
    size_t remaining = size;
    size_t off = offset;
    size_t copied = 0;

    while (remaining > 0) {
      uint32_t cluster_index = (uint32_t)(off / fs->bytes_per_cluster);
      uint32_t within = (uint32_t)(off % fs->bytes_per_cluster);
      uint32_t cluster = 0;
      uint8_t *buf;
      size_t chunk;
      int result =
          fat32_get_nth_cluster(fs, fn->start_cluster, cluster_index, &cluster);

      if (result < 0)
        return (copied > 0) ? (int)copied : result;
      buf = kmalloc(fs->bytes_per_cluster);
      if (buf == NULL)
        return (copied > 0) ? (int)copied : -ENOMEM;
      result = fat32_read_cluster(fs, cluster, buf);
      if (result < 0) {
        kfree(buf);
        return (copied > 0) ? (int)copied : result;
      }
      chunk = fs->bytes_per_cluster - within;
      if (chunk > remaining)
        chunk = remaining;
      memcpy(buf + within, in + copied, chunk);
      result = fat32_write_cluster(fs, cluster, buf);
      kfree(buf);
      if (result < 0)
        return (copied > 0) ? (int)copied : result;
      copied += chunk;
      off += chunk;
      remaining -= chunk;
    }
    if ((uint32_t)off > fn->size)
      fn->size = (uint32_t)off;
    node->size = fn->size;
    {
      int result = fat32_sync_node(fn);
      if (result < 0)
        return (copied > 0) ? (int)copied : result;
    }
    return (int)copied;
  }

  while (done < size) {
    size_t file_offset = offset + done;
    uint64_t page_index = file_offset / ATTO_PAGE_SIZE;
    size_t in_page = file_offset % ATTO_PAGE_SIZE;
    size_t chunk = ATTO_PAGE_SIZE - in_page;
    struct page_cache_page *page;
    uint8_t *data;
    int error = 0;

    if (chunk > size - done)
      chunk = size - done;

    page = page_cache_get_page(cache, node, page_index, fat32_cache_load, fn,
                               &error);
    if (page == NULL) {
      (void)page_cache_kernel_sync_owner(node);
      return done > 0 ? (int)done : error;
    }
    data = page_cache_map(cache, page);
    if (data == NULL) {
      page_cache_put(cache, page);
      (void)page_cache_kernel_sync_owner(node);
      return done > 0 ? (int)done : -EIO;
    }
    memcpy(data + in_page, (const uint8_t *)buffer + done, chunk);
    page_cache_mark_dirty(cache, page);
    page_cache_put(cache, page);
    done += chunk;
  }

  if ((uint32_t)(offset + size) > fn->size)
    fn->size = (uint32_t)(offset + size);
  node->size = fn->size;
  {
    int result = fat32_sync_node(fn);

    if (result < 0)
      return (done > 0) ? (int)done : result;
  }
  return (int)done;
}

static struct vfs_node *fat32_lookup_op(struct vfs_node *dir, const char *name,
                                        size_t length) {
  struct fat32_node *dn = fat32_node_of(dir);
  struct fat_dirent de;
  char tmp[256];
  int result;

  if (dn == NULL || dir->type != VFS_DIR)
    return NULL;
  if (length == 0 || length >= sizeof(tmp))
    return NULL;
  memcpy(tmp, name, length);
  tmp[length] = '\0';

  if (strcmp(tmp, ".") == 0 || strcmp(tmp, "..") == 0)
    return NULL;

  result = fat32_dir_find(dn->fs, dn->start_cluster, tmp, &de);
  if (result < 0)
    return NULL;
  {
    struct vfs_node *node = fat32_make_vnode(dn->fs, &de, false);
    if (node != NULL)
      node->parent = dir;
    return node;
  }
}

static int fat32_readdir_op(struct vfs_node *dir, size_t index, char *name,
                            size_t name_size, enum vfs_type *type) {
  struct fat32_node *dn = fat32_node_of(dir);
  struct fat_dirent de;
  int result;

  if (dn == NULL || dir->type != VFS_DIR)
    return -ENOTDIR;
  result = fat32_dir_read_at(dn->fs, dn->start_cluster, index, &de);
  if (result < 0)
    return result;
  fat_strlcpy(name, de.name, name_size);
  if (type != NULL)
    *type = (de.attr & FAT_ATTR_DIRECTORY) ? VFS_DIR : VFS_FILE;
  return 0;
}

static int fat32_write_dirent_preserve(struct fat32_fs *fs,
                                       uint32_t dir_cluster, const char *name,
                                       uint8_t attr, uint32_t first_cluster,
                                       uint32_t size, uint16_t create_time,
                                       uint16_t create_date, uint16_t adate,
                                       uint16_t write_time, uint16_t write_date,
                                       struct fat_dirent *out) {
  uint8_t short_name[11];
  uint8_t entry[32];
  uint32_t needed;
  uint32_t offset;
  size_t name_len = strlen(name);
  int result;
  uint32_t lfn_count = 0;

  result = fat32_make_unique_short(fs, dir_cluster, name, short_name);
  if (result < 0)
    return result;

  if (fat_needs_lfn(name))
    lfn_count = (uint32_t)((name_len + 12) / 13);
  needed = lfn_count + 1;

  result = fat32_dir_find_free(fs, dir_cluster, needed, &offset);
  if (result < 0)
    return result;

  if (lfn_count > 0) {
    uint32_t seq;
    uint8_t checksum = fat_lfn_checksum(short_name);

    for (seq = lfn_count; seq >= 1; seq--) {
      size_t i;
      size_t char_index = (size_t)(seq - 1) * 13U;
      static const uint8_t off[13] = {1,  3,  5,  7,  9,  14, 16,
                                      18, 20, 22, 24, 28, 30};

      memset(entry, 0xFF, sizeof(entry));
      entry[0] = (uint8_t)seq;
      if (seq == lfn_count)
        entry[0] |= 0x40U;
      entry[11] = FAT_ATTR_LFN;
      entry[12] = 0;
      entry[13] = checksum;
      entry[26] = 0;
      entry[27] = 0;

      for (i = 0; i < 13; i++) {
        uint16_t ch = 0xFFFFU;
        size_t idx = char_index + i;

        if (idx < name_len)
          ch = (uint8_t)name[idx];
        else if (idx == name_len)
          ch = 0x0000;
        wr_le16(entry + off[i], ch);
      }
      result = fat32_dir_write_entry(fs, dir_cluster,
                                     offset + (lfn_count - seq) * 32, entry);
      if (result < 0)
        return result;
    }
  }

  memset(entry, 0, sizeof(entry));
  memcpy(entry, short_name, 11);
  entry[11] = attr;
  {
    uint8_t ntcase = 0;
    bool base_has_lower = false;
    bool base_has_upper = false;
    bool ext_has_lower = false;
    bool ext_has_upper = false;
    const char *dot = NULL;
    const char *p;

    for (p = name; *p != '\0'; p++) {
      if (*p == '.')
        dot = p;
    }
    for (p = name; *p != '\0' && (dot == NULL || p < dot); p++) {
      if (*p >= 'a' && *p <= 'z')
        base_has_lower = true;
      if (*p >= 'A' && *p <= 'Z')
        base_has_upper = true;
    }
    if (dot != NULL) {
      for (p = dot + 1; *p != '\0'; p++) {
        if (*p >= 'a' && *p <= 'z')
          ext_has_lower = true;
        if (*p >= 'A' && *p <= 'Z')
          ext_has_upper = true;
      }
    }
    if (base_has_lower && !base_has_upper)
      ntcase |= 0x08;
    if (ext_has_lower && !ext_has_upper)
      ntcase |= 0x10;
    entry[12] = ntcase;
  }
  wr_le16(entry + 14, create_time);
  wr_le16(entry + 16, create_date);
  wr_le16(entry + 18, adate);
  wr_le16(entry + 20, (uint16_t)((first_cluster >> 16) & 0xFFFFU));
  wr_le16(entry + 22, write_time);
  wr_le16(entry + 24, write_date);
  wr_le16(entry + 26, (uint16_t)(first_cluster & 0xFFFFU));
  wr_le32(entry + 28, size);
  result =
      fat32_dir_write_entry(fs, dir_cluster, offset + lfn_count * 32, entry);
  if (result < 0)
    return result;

  if (out != NULL)
    fat32_fill_dirent(out, entry, name, dir_cluster, offset, lfn_count + 1);
  return 0;
}

static int fat32_update_dotdot(struct fat32_fs *fs, uint32_t dir_cluster,
                               uint32_t parent_cluster) {
  uint8_t entry[32];
  int result;

  result = fat32_dir_read_entry(fs, dir_cluster, 32, entry);
  if (result < 0)
    return result;
  if (entry[0] != '.' || entry[1] != '.')
    return -EIO;
  if (parent_cluster == fs->bpb.root_cluster)
    parent_cluster = 0;
  wr_le16(entry + 20, (uint16_t)((parent_cluster >> 16) & 0xFFFFU));
  wr_le16(entry + 26, (uint16_t)(parent_cluster & 0xFFFFU));
  return fat32_dir_write_entry(fs, dir_cluster, 32, entry);
}

static bool fat32_dir_is_empty(struct fat32_fs *fs, uint32_t dir_cluster);

static int fat32_rename_op(struct vfs_node *old_dir, const char *old_name,
                           struct vfs_node *new_dir, const char *new_name) {
  struct fat32_node *odn = fat32_node_of(old_dir);
  struct fat32_node *ndn = fat32_node_of(new_dir);
  struct fat_dirent src;
  struct fat_dirent dst;
  struct fat_dirent created;
  int result;
  bool same_dir;

  if (odn == NULL || ndn == NULL)
    return -EINVAL;
  if (odn->fs != ndn->fs)
    return -EXDEV;
  if (old_dir->type != VFS_DIR || new_dir->type != VFS_DIR)
    return -ENOTDIR;
  if (!fat_name_is_valid(old_name) || !fat_name_is_valid(new_name))
    return -EINVAL;
  if (strcmp(old_name, ".") == 0 || strcmp(old_name, "..") == 0 ||
      strcmp(new_name, ".") == 0 || strcmp(new_name, "..") == 0)
    return -EINVAL;

  same_dir = (odn->start_cluster == ndn->start_cluster);

  result = fat32_dir_find(odn->fs, odn->start_cluster, old_name, &src);
  if (result < 0)
    return result;

  result = fat32_dir_find(odn->fs, ndn->start_cluster, new_name, &dst);
  if (result == 0) {
    bool src_is_dir = (src.attr & FAT_ATTR_DIRECTORY) != 0;
    bool dst_is_dir = (dst.attr & FAT_ATTR_DIRECTORY) != 0;

    if (dst.dir_cluster == src.dir_cluster && dst.dir_offset == src.dir_offset)
      return 0;
    if (dst_is_dir && !src_is_dir)
      return -EISDIR;
    if (!dst_is_dir && src_is_dir)
      return -ENOTDIR;
    if (dst_is_dir) {
      if (!fat32_dir_is_empty(odn->fs, dst.first_cluster))
        return -ENOTEMPTY;
    }

    if (dst.first_cluster != 0 &&
        fat32_valid_cluster(odn->fs, dst.first_cluster)) {
      result = fat32_free_chain(odn->fs, dst.first_cluster);
      if (result < 0)
        return result;
    }
    result = fat32_dir_mark_removed(odn->fs, &dst);
    if (result < 0)
      return result;

    {
      uint32_t short_off = dst.dir_offset + (dst.entry_count - 1) * 32;
      fat32_cache_remove(odn->fs, dst.dir_cluster, short_off);
    }
  } else if (result != -ENOENT) {
    return result;
  }

  /* Remove old name entries. */
  result = fat32_dir_mark_removed(odn->fs, &src);
  if (result < 0)
    return result;

  /* Write new name with preserved metadata. */
  result = fat32_write_dirent_preserve(
      odn->fs, ndn->start_cluster, new_name, src.attr, src.first_cluster,
      src.size, src.create_time, src.create_date, src.adate, src.write_time,
      src.write_date, &created);
  if (result < 0)
    return result;

  /* If moving a directory, update its ".." entry. */
  if ((src.attr & FAT_ATTR_DIRECTORY) != 0 && !same_dir) {
    result =
        fat32_update_dotdot(odn->fs, src.first_cluster, ndn->start_cluster);
    if (result < 0)
      return result;
  }

  /* Update cached vnode. */
  {
    uint32_t old_short_off = src.dir_offset + (src.entry_count - 1) * 32;
    struct fat32_node *cached =
        fat32_cache_find(odn->fs, src.dir_cluster, old_short_off, false);

    if (cached != NULL) {
      cached->dir_cluster = created.dir_cluster;
      cached->dir_offset = created.dir_offset + (created.entry_count - 1) * 32;
      if (cached->vnode != NULL) {
        fat_strlcpy(cached->vnode->name, new_name, sizeof(cached->vnode->name));
        cached->vnode->parent = new_dir;
      }
    }
  }

  (void)same_dir;
  return 0;
}

static int fat32_truncate_op(struct vfs_node *node, uint64_t size) {
  struct fat32_node *fn = fat32_node_of(node);
  struct fat32_fs *fs;
  struct page_cache *cache;
  uint32_t old_size;
  int result;

  if (fn == NULL)
    return -EINVAL;
  if (node->type == VFS_DIR)
    return -EISDIR;
  if (size > 0xFFFFFFFFULL)
    return -EINVAL;
  fs = fn->fs;
  old_size = fn->size;
  (void)page_cache_kernel_sync_owner(node);

  if ((uint32_t)size == old_size) {
    fn->vnode->size = fn->size;
    return fat32_sync_node(fn);
  }

  if ((uint32_t)size < old_size) {
    uint32_t new_size = (uint32_t)size;

    if (new_size == 0) {
      if (fn->start_cluster != 0 &&
          fat32_valid_cluster(fs, fn->start_cluster)) {
        result = fat32_free_chain(fs, fn->start_cluster);
        if (result < 0)
          return result;
      }
      fn->start_cluster = 0;
    } else {
      uint32_t last_index = (new_size - 1) / fs->bytes_per_cluster;
      uint32_t last_cluster = 0;
      uint32_t next = 0;

      result = fat32_get_nth_cluster(fs, fn->start_cluster, last_index,
                                     &last_cluster);
      if (result < 0)
        return result;

      /* Zero tail in the kept cluster. */
      {
        uint32_t within = new_size % fs->bytes_per_cluster;

        if (within != 0) {
          uint8_t *buf = kmalloc(fs->bytes_per_cluster);

          if (buf == NULL)
            return -ENOMEM;
          result = fat32_read_cluster(fs, last_cluster, buf);
          if (result < 0) {
            kfree(buf);
            return result;
          }
          memset(buf + within, 0, fs->bytes_per_cluster - within);
          result = fat32_write_cluster(fs, last_cluster, buf);
          kfree(buf);
          if (result < 0)
            return result;
        }
      }

      result = fat32_read_fat(fs, last_cluster, &next);
      if (result < 0)
        return result;
      if (next < FAT32_EOC && fat32_valid_cluster(fs, next)) {
        result = fat32_write_fat(fs, last_cluster, 0x0FFFFFFFU);
        if (result < 0)
          return result;
        result = fat32_free_chain(fs, next);
        if (result < 0)
          return result;
      } else if (next != 0 && next < FAT32_EOC &&
                 !fat32_valid_cluster(fs, next)) {
        return -EIO;
      }
    }

    fn->size = (uint32_t)size;
    if (fn->vnode != NULL)
      fn->vnode->size = fn->size;
    {
      int sync_result = fat32_sync_node(fn);
      cache = page_cache_kernel();
      if (cache != NULL)
        page_cache_drop_owner(cache, node);
      return sync_result;
    }
  }

  /* Grow: zero-fill [old_size, new_size). */
  {
    uint32_t new_size = (uint32_t)size;
    uint32_t pos = old_size;

    while (pos < new_size) {
      uint32_t cluster_index = pos / fs->bytes_per_cluster;
      uint32_t within = pos % fs->bytes_per_cluster;
      uint32_t chunk = fs->bytes_per_cluster - within;
      uint32_t cluster = 0;
      uint8_t *buf;

      if (pos + chunk > new_size)
        chunk = new_size - pos;

      result =
          fat32_ensure_cluster(fs, &fn->start_cluster, cluster_index, &cluster);
      if (result < 0)
        return result;

      buf = kmalloc(fs->bytes_per_cluster);
      if (buf == NULL)
        return -ENOMEM;
      if (within == 0 && chunk == fs->bytes_per_cluster) {
        memset(buf, 0, fs->bytes_per_cluster);
      } else {
        result = fat32_read_cluster(fs, cluster, buf);
        if (result < 0) {
          kfree(buf);
          return result;
        }
        memset(buf + within, 0, chunk);
      }
      result = fat32_write_cluster(fs, cluster, buf);
      kfree(buf);
      if (result < 0)
        return result;

      pos += chunk;
    }

    fn->size = new_size;
    if (fn->vnode != NULL)
      fn->vnode->size = fn->size;
    {
      int sync_result = fat32_sync_node(fn);
      cache = page_cache_kernel();
      if (cache != NULL)
        page_cache_drop_owner(cache, node);
      return sync_result;
    }
  }
}

static bool fat32_stat_op(struct vfs_node *node, struct atto_stat *st) {
  struct fat32_node *fn = fat32_node_of(node);

  if (fn == NULL || st == NULL)
    return false;

  st->size = fn->size;
  st->mode = node->mode;
  st->uid = 0;
  st->gid = 0;
  st->type = node->type == VFS_DIR ? ATTO_STAT_DIR : ATTO_STAT_FILE;
  st->pad = 0;
  st->ino = (uint64_t)(uintptr_t)fn;
  st->dev = (uint64_t)(uintptr_t)fn->fs;
  return true;
}

static int fat32_init_dir_cluster(struct fat32_fs *fs, uint32_t cluster,
                                  uint32_t parent_cluster) {
  uint8_t *buf = kmalloc(fs->bytes_per_cluster);
  uint16_t date;
  uint16_t timev;
  int result;

  if (buf == NULL)
    return -ENOMEM;
  memset(buf, 0, fs->bytes_per_cluster);
  fat32_make_dos_time(&date, &timev);

  /* "." */
  memset(buf, ' ', 11);
  buf[0] = '.';
  buf[11] = FAT_ATTR_DIRECTORY;
  wr_le16(buf + 14, timev);
  wr_le16(buf + 16, date);
  wr_le16(buf + 18, date);
  wr_le16(buf + 20, (uint16_t)((cluster >> 16) & 0xFFFFU));
  wr_le16(buf + 22, timev);
  wr_le16(buf + 24, date);
  wr_le16(buf + 26, (uint16_t)(cluster & 0xFFFFU));
  wr_le32(buf + 28, 0);

  /* ".." */
  memset(buf + 32, ' ', 11);
  buf[32] = '.';
  buf[33] = '.';
  buf[32 + 11] = FAT_ATTR_DIRECTORY;
  wr_le16(buf + 32 + 14, timev);
  wr_le16(buf + 32 + 16, date);
  wr_le16(buf + 32 + 18, date);
  if (parent_cluster == fs->bpb.root_cluster)
    parent_cluster = 0;
  wr_le16(buf + 32 + 20, (uint16_t)((parent_cluster >> 16) & 0xFFFFU));
  wr_le16(buf + 32 + 22, timev);
  wr_le16(buf + 32 + 24, date);
  wr_le16(buf + 32 + 26, (uint16_t)(parent_cluster & 0xFFFFU));
  wr_le32(buf + 32 + 28, 0);

  result = fat32_write_cluster(fs, cluster, buf);
  kfree(buf);
  return result;
}

static int fat32_create_op(struct vfs_node *dir, const char *name,
                           enum vfs_type type, uint32_t mode,
                           struct vfs_node **result_out) {
  struct fat32_node *dn = fat32_node_of(dir);
  struct fat_dirent de;
  struct fat_dirent created;
  uint32_t first_cluster = 0;
  uint8_t attr;
  int result;

  (void)mode;
  if (dn == NULL || dir->type != VFS_DIR)
    return -ENOTDIR;
  if (!fat_name_is_valid(name))
    return -EINVAL;

  result = fat32_dir_find(dn->fs, dn->start_cluster, name, &de);
  if (result == 0)
    return -EEXIST;
  if (result != -ENOENT)
    return result;

  attr = (type == VFS_DIR) ? FAT_ATTR_DIRECTORY : FAT_ATTR_ARCHIVE;
  if (type == VFS_DIR) {
    result = fat32_alloc_cluster(dn->fs, &first_cluster);
    if (result < 0)
      return result;
    result = fat32_init_dir_cluster(dn->fs, first_cluster, dn->start_cluster);
    if (result < 0) {
      (void)fat32_free_chain(dn->fs, first_cluster);
      return result;
    }
  }

  result = fat32_write_dirent(dn->fs, dn->start_cluster, name, attr,
                              first_cluster, 0, &created);
  if (result < 0) {
    if (type == VFS_DIR && first_cluster != 0)
      (void)fat32_free_chain(dn->fs, first_cluster);
    return result;
  }

  {
    struct vfs_node *node = fat32_make_vnode(dn->fs, &created, false);

    if (node == NULL)
      return -ENOMEM;
    node->parent = dir;
    if (result_out != NULL)
      *result_out = node;
  }
  return 0;
}

static bool fat32_dir_is_empty(struct fat32_fs *fs, uint32_t dir_cluster) {
  uint64_t index = 0;
  struct fat_dirent de;

  for (;;) {
    int result = fat32_dir_read_at(fs, dir_cluster, index, &de);

    if (result == -ENOENT)
      return true;
    if (result < 0)
      return false;
    if (strcmp(de.name, ".") != 0 && strcmp(de.name, "..") != 0)
      return false;
    index++;
  }
}

static int fat32_unlink_op(struct vfs_node *dir, const char *name) {
  struct fat32_node *dn = fat32_node_of(dir);
  struct fat_dirent de;
  int result;

  if (dn == NULL || dir->type != VFS_DIR)
    return -ENOTDIR;
  if (strcmp(name, ".") == 0 || strcmp(name, "..") == 0)
    return -EINVAL;

  result = fat32_dir_find(dn->fs, dn->start_cluster, name, &de);
  if (result < 0)
    return result;

  if ((de.attr & FAT_ATTR_DIRECTORY) != 0) {
    if (!fat32_dir_is_empty(dn->fs, de.first_cluster))
      return -ENOTEMPTY;
  }

  if (de.first_cluster != 0 && fat32_valid_cluster(dn->fs, de.first_cluster)) {
    result = fat32_free_chain(dn->fs, de.first_cluster);
    if (result < 0)
      return result;
  }

  result = fat32_dir_mark_removed(dn->fs, &de);
  if (result < 0)
    return result;

  {
    uint32_t short_off = de.dir_offset + (de.entry_count - 1) * 32;
    fat32_cache_remove(dn->fs, de.dir_cluster, short_off);
  }
  return 0;
}

static int fat32_writepage_op(struct vfs_node *node, uint64_t page_index,
                              const void *data, size_t size) {
  struct fat32_node *fn = fat32_node_of(node);
  struct fat32_fs *fs;
  size_t offset;
  size_t done = 0;

  if (fn == NULL || data == NULL)
    return -EINVAL;
  fs = fn->fs;
  offset = (size_t)(page_index * ATTO_PAGE_SIZE);
  if ((uint64_t)offset >= fn->size)
    return 0;
  if ((uint64_t)offset + size > fn->size)
    size = (size_t)((uint64_t)fn->size - offset);
  if (size == 0)
    return 0;

  while (done < size) {
    uint32_t cluster_index =
        (uint32_t)((offset + done) / fs->bytes_per_cluster);
    uint32_t within = (uint32_t)((offset + done) % fs->bytes_per_cluster);
    uint32_t cluster = 0;
    uint8_t *buf;
    size_t chunk = fs->bytes_per_cluster - within;
    int result =
        fat32_get_nth_cluster(fs, fn->start_cluster, cluster_index, &cluster);

    if (result < 0)
      return result;
    if (chunk > size - done)
      chunk = size - done;
    buf = kmalloc(fs->bytes_per_cluster);
    if (buf == NULL)
      return -ENOMEM;
    result = fat32_read_cluster(fs, cluster, buf);
    if (result < 0) {
      kfree(buf);
      return result;
    }
    memcpy(buf + within, (const uint8_t *)data + done, chunk);
    result = fat32_write_cluster(fs, cluster, buf);
    kfree(buf);
    if (result < 0)
      return result;
    done += chunk;
  }
  return (int)size;
}

static int fat32_sync_op(struct vfs_node *node) {
  struct fat32_node *fn = fat32_node_of(node);
  int result;

  if (fn == NULL)
    return -EINVAL;
  result = page_cache_kernel_sync_owner(node) ? 0 : -EIO;
  if (result < 0)
    return result;
  result = fat32_sync_node(fn);
  if (result < 0)
    return result;
  result = fat32_write_fsinfo(fn->fs);
  if (result < 0)
    return result;
  return 0;
}

static void fat32_destroy_op(struct vfs_node *node) {
  struct page_cache *cache = page_cache_kernel();

  /* node->private_data is owned by cache; do not free here. */
  if (cache != NULL) {
    (void)page_cache_kernel_sync_owner(node);
    page_cache_drop_owner(cache, node);
  }
}

static const struct vfs_ops fat32_ops = {
    .lookup = fat32_lookup_op,
    .read = fat32_read_op,
    .write = fat32_write_op,
    .create = fat32_create_op,
    .unlink = fat32_unlink_op,
    .rename = fat32_rename_op,
    .truncate = fat32_truncate_op,
    .stat = fat32_stat_op,
    .sync = fat32_sync_op,
    .readdir = fat32_readdir_op,
    .destroy = fat32_destroy_op,
    .writepage = fat32_writepage_op,
};

static bool fat32_parse_bpb(struct fat32_fs *fs, struct fat32_bpb *bpb) {
  uint8_t sector[512];
  uint32_t total_sectors;
  uint32_t fat_sectors;
  uint32_t data_sectors;
  uint32_t count_of_clusters;
  uint16_t bps;
  uint8_t spc;
  int result;

  result = fat32_read_bytes(fs, 0, sector, sizeof(sector));
  if (result < 0)
    return false;
  if (rd_le16(sector + 510) != 0xAA55U)
    return false;

  bps = rd_le16(sector + 11);
  spc = sector[13];
  bpb->reserved_sectors = rd_le16(sector + 14);
  bpb->fat_count = sector[16];
  bpb->root_cluster = rd_le32(sector + 44);
  bpb->fsinfo_sector = rd_le16(sector + 48);
  bpb->backup_boot_sector = rd_le16(sector + 50);
  bpb->sectors_per_fat = rd_le32(sector + 36);
  bpb->bytes_per_sector = bps;
  bpb->sectors_per_cluster = spc;

  if (bps != 512 && bps != 1024 && bps != 2048 && bps != 4096)
    return false;
  if (fs->device != NULL && fs->device->sector_size != 0 &&
      bps != fs->device->sector_size)
    return false;
  if (spc == 0 || (spc & (spc - 1)) != 0)
    return false;
  if ((uint32_t)bps * spc > 64 * 1024)
    return false;
  if (bpb->reserved_sectors == 0)
    return false;
  if (bpb->fat_count == 0 || bpb->fat_count > 2)
    return false;
  if (rd_le16(sector + 17) != 0)
    return false; /* FAT32 must have root_ent_cnt == 0 */
  if (rd_le16(sector + 22) != 0)
    return false; /* FAT32 must use sectors_per_fat_32 */
  if (bpb->sectors_per_fat == 0)
    return false;

  total_sectors = rd_le16(sector + 19);
  if (total_sectors == 0)
    total_sectors = rd_le32(sector + 32);
  if (total_sectors == 0)
    return false;

  fat_sectors = (uint32_t)bpb->fat_count * bpb->sectors_per_fat;
  if (total_sectors <= bpb->reserved_sectors + fat_sectors)
    return false;
  data_sectors = total_sectors - bpb->reserved_sectors - fat_sectors;
  count_of_clusters = data_sectors / spc;
  if (count_of_clusters < 65525) {
    printk("atto: fat32: rejecting non-FAT32 volume (clusters=%u)\n",
           (unsigned int)count_of_clusters);
    return false;
  }

  bpb->total_sectors = total_sectors;
  bpb->fat_start_sector = bpb->reserved_sectors;
  bpb->data_start_sector = bpb->reserved_sectors + fat_sectors;
  bpb->cluster_count = count_of_clusters;

  if (bpb->root_cluster < 2 || bpb->root_cluster >= count_of_clusters + 2)
    return false;

  return true;
}

static int fat32_load_fsinfo(struct fat32_fs *fs) {
  uint8_t sector[512];
  uint64_t offset;
  uint32_t free_clusters;
  uint32_t next_free;
  int result;

  fs->free_clusters = 0xFFFFFFFFU;
  fs->next_free = 2;
  fs->fsinfo_dirty = false;

  if (fs->bpb.fsinfo_sector == 0 || fs->bpb.fsinfo_sector == 0xFFFFU ||
      fs->bpb.bytes_per_sector != 512)
    return fat32_count_free_clusters(fs);

  offset = (uint64_t)fs->bpb.fsinfo_sector * fs->bpb.bytes_per_sector;
  result = fat32_read_bytes(fs, offset, sector, sizeof(sector));
  if (result < 0)
    return result;
  if (rd_le32(sector + 0) != 0x41615252U ||
      rd_le32(sector + 484) != 0x61417272U || rd_le16(sector + 510) != 0xAA55U)
    return fat32_count_free_clusters(fs);

  free_clusters = rd_le32(sector + 488);
  next_free = rd_le32(sector + 492);
  if (free_clusters <= fs->bpb.cluster_count)
    fs->free_clusters = free_clusters;
  if (next_free >= 2 && next_free < fs->bpb.cluster_count + 2)
    fs->next_free = next_free;
  if (fs->free_clusters == 0xFFFFFFFFU)
    return fat32_count_free_clusters(fs);
  return 0;
}

static int fat32_validate_fat(struct fat32_fs *fs) {
  uint32_t media = 0;
  uint32_t eoc = 0;
  int result;

  result = fat32_read_fat(fs, 0, &media);
  if (result < 0)
    return result;
  result = fat32_read_fat(fs, 1, &eoc);
  if (result < 0)
    return result;
  if ((media & 0xFFU) != 0xF8U)
    return -EINVAL;
  if ((eoc & 0x0FFFFFFFU) < 0x0FFFFFF8U)
    return -EINVAL;
  return 0;
}

bool fat32_probe(struct block_device *device) {
  struct fat32_fs fs;
  struct fat32_bpb bpb;

  if (device == NULL)
    return false;
  memset(&fs, 0, sizeof(fs));
  fs.device = device;
  if (!fat32_parse_bpb(&fs, &bpb))
    return false;
  fs.bpb = bpb;
  fs.bytes_per_cluster =
      (uint32_t)bpb.bytes_per_sector * bpb.sectors_per_cluster;
  if (fat32_validate_fat(&fs) < 0)
    return false;
  return true;
}

bool fat32_mount(struct block_device *device, const char *mount_path) {
  struct fat32_fs *fs;
  struct vfs_node *root;
  struct fat_dirent root_de;
  int result;

  if (device == NULL || mount_path == NULL)
    return false;

  fs = kmalloc(sizeof(*fs));
  if (fs == NULL)
    return false;
  memset(fs, 0, sizeof(*fs));
  fs->device = device;

  if (!fat32_parse_bpb(fs, &fs->bpb)) {
    kfree(fs);
    return false;
  }

  fs->bytes_per_cluster =
      (uint32_t)fs->bpb.bytes_per_sector * fs->bpb.sectors_per_cluster;
  result = fat32_validate_fat(fs);
  if (result < 0) {
    printk("atto: fat32: invalid FAT on %s (%d)\n", device->name, result);
    kfree(fs);
    return false;
  }

  result = fat32_load_fsinfo(fs);
  if (result < 0) {
    printk("atto: fat32: fsinfo load failed on %s (%d)\n", device->name,
           result);
    kfree(fs);
    return false;
  }

  memset(&root_de, 0, sizeof(root_de));
  root_de.attr = FAT_ATTR_DIRECTORY;
  root_de.first_cluster = fs->bpb.root_cluster;
  root = fat32_make_vnode(fs, &root_de, true);
  if (root == NULL) {
    kfree(fs);
    return false;
  }

  if (!vfs_mount(mount_path, root)) {
    /* no destroy path; cache entry leaked on failure is acceptable here */
    kfree(root->private_data);
    kfree(root);
    kfree(fs);
    return false;
  }

  printk("atto: fat32 mounted %s at %s (clusters=%u free=%u)\n", device->name,
         mount_path, (unsigned int)fs->bpb.cluster_count,
         (unsigned int)fs->free_clusters);
  return true;
}

const struct fs_driver fat32_fs_driver = {
    .name = "fat32",
    .probe = fat32_probe,
    .mount = fat32_mount,
};
