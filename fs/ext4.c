/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/block.h>
#include <atto/errno.h>
#include <atto/ext2.h>
#include <atto/ext2_bitmap.h>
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

#define EXT4_SUPER_MAGIC 0xEF53U
#define EXT4_SUPER_OFFSET 1024U
#define EXT4_ROOT_INO 2U

#define EXT4_FT_REG_FILE 1U
#define EXT4_FT_DIR 2U
#define EXT4_FT_SYMLINK 7U

#define EXT4_S_IFREG 0100000U
#define EXT4_S_IFDIR 0040000U
#define EXT4_S_IFLNK 0120000U

#define EXT4_NDIR_BLOCKS 12U
#define EXT4_IND_BLOCK 12U
#define EXT4_DIND_BLOCK 13U
#define EXT4_N_BLOCKS 15U

#define EXT4_EXTENTS_FL 0x00080000U
#define EXT4_FEATURE_COMPAT_HAS_JOURNAL 0x0004U
#define EXT4_FEATURE_INCOMPAT_FILETYPE 0x0002U
#define EXT4_FEATURE_INCOMPAT_RECOVER 0x0004U
#define EXT4_FEATURE_INCOMPAT_EXTENTS 0x0040U
#define EXT4_FEATURE_INCOMPAT_64BIT 0x0080U
#define EXT4_FEATURE_INCOMPAT_FLEX_BG 0x0200U
#define EXT4_FEATURE_RO_COMPAT_SPARSE_SUPER 0x0001U
#define EXT4_FEATURE_RO_COMPAT_LARGE_FILE 0x0002U
#define EXT4_FEATURE_RO_COMPAT_HUGE_FILE 0x0008U
#define EXT4_FEATURE_RO_COMPAT_EXTRA_ISIZE 0x0040U
#define EXT4_FEATURE_RO_COMPAT_DIR_NLINK 0x0020U
#define EXT4_FEATURE_RO_COMPAT_METADATA_CSUM 0x0400U

#define JBD2_MAGIC 0xc03b3998U
#define JBD2_DESCRIPTOR_BLOCK 1U
#define JBD2_COMMIT_BLOCK 2U
#define JBD2_SUPERBLOCK_V1 3U
#define JBD2_SUPERBLOCK_V2 4U
#define JBD2_REVOKE_BLOCK 5U
#define JBD2_FLAG_ESCAPE 1U
#define JBD2_FLAG_SAME_UUID 2U
#define JBD2_FLAG_LAST_TAG 8U

struct ext4_extent_header {
  uint16_t eh_magic, eh_entries, eh_max, eh_depth;
  uint32_t eh_generation;
};
struct ext4_extent {
  uint32_t ee_block;
  uint16_t ee_len, ee_start_hi;
  uint32_t ee_start_lo;
};
struct ext4_extent_idx {
  uint32_t ei_block, ei_leaf_lo;
  uint16_t ei_leaf_hi, ei_unused;
};

struct ext4_super {
  uint32_t s_inodes_count;
  uint32_t s_blocks_count;
  uint32_t s_r_blocks_count;
  uint32_t s_free_blocks_count;
  uint32_t s_free_inodes_count;
  uint32_t s_first_data_block;
  uint32_t s_log_block_size;
  uint32_t s_log_frag_size;
  uint32_t s_blocks_per_group;
  uint32_t s_frags_per_group;
  uint32_t s_inodes_per_group;
  uint32_t s_mtime;
  uint32_t s_wtime;
  uint16_t s_mnt_count;
  uint16_t s_max_mnt_count;
  uint16_t s_magic;
  uint16_t s_state;
  uint16_t s_errors;
  uint16_t s_minor_rev_level;
  uint32_t s_lastcheck;
  uint32_t s_checkinterval;
  uint32_t s_creator_os;
  uint32_t s_rev_level;
  uint16_t s_def_resuid;
  uint16_t s_def_resgid;
  uint32_t s_first_ino;
  uint16_t s_inode_size;
  uint16_t s_block_group_nr;
  uint32_t s_feature_compat;
  uint32_t s_feature_incompat;
  uint32_t s_feature_ro_compat;
  uint8_t s_uuid[16];
  uint8_t s_volume_name[16];
  uint8_t s_last_mounted[64];
  uint32_t s_algo_bitmap;
  uint32_t s_journal_inum;
  uint8_t s_journal_uuid[16];
  uint16_t s_desc_size;
  uint32_t s_blocks_count_hi;
  uint32_t s_free_blocks_count_hi;
  uint16_t s_min_extra_isize;
  uint16_t s_want_extra_isize;
};

struct ext4_group_desc {
  uint32_t bg_block_bitmap;
  uint32_t bg_inode_bitmap;
  uint32_t bg_inode_table;
  uint16_t bg_free_blocks_count;
  uint16_t bg_free_inodes_count;
  uint16_t bg_used_dirs_count;
  uint16_t bg_pad;
  uint32_t bg_exclude_bitmap_lo;
  uint16_t bg_block_bitmap_csum_lo;
  uint16_t bg_inode_bitmap_csum_lo;
  uint16_t bg_itable_unused_lo;
  uint16_t bg_checksum;
  uint32_t bg_block_bitmap_hi;
  uint32_t bg_inode_bitmap_hi;
  uint32_t bg_inode_table_hi;
  uint16_t bg_free_blocks_count_hi;
  uint16_t bg_free_inodes_count_hi;
  uint16_t bg_used_dirs_count_hi;
  uint16_t bg_itable_unused_hi;
  uint32_t bg_exclude_bitmap_hi;
  uint16_t bg_block_bitmap_csum_hi;
  uint16_t bg_inode_bitmap_csum_hi;
  uint32_t bg_reserved;
};

struct ext4_inode {
  uint16_t i_mode;
  uint16_t i_uid;
  uint32_t i_size;
  uint32_t i_atime;
  uint32_t i_ctime;
  uint32_t i_mtime;
  uint32_t i_dtime;
  uint16_t i_gid;
  uint16_t i_links_count;
  uint32_t i_blocks;
  uint32_t i_flags;
  uint32_t i_osd1;
  uint32_t i_block[EXT4_N_BLOCKS];
  uint32_t i_generation;
  uint32_t i_file_acl;
  uint32_t i_size_high;
  uint32_t i_obso_faddr;
  uint16_t i_blocks_high;
  uint16_t i_file_acl_high;
  uint16_t i_uid_high;
  uint16_t i_gid_high;
  uint16_t i_checksum_lo;
  uint16_t i_reserved;
  uint16_t i_extra_isize;
  uint16_t i_checksum_hi;
  uint32_t i_ctime_extra;
  uint32_t i_mtime_extra;
  uint32_t i_atime_extra;
  uint32_t i_crtime;
  uint32_t i_crtime_extra;
  uint32_t i_version_hi;
  uint32_t i_projid;
  uint8_t i_extra[128];
};

struct ext4_dirent {
  uint32_t inode;
  uint16_t rec_len;
  uint8_t name_len;
  uint8_t file_type;
};

struct ext4_journal {
  bool ready;
  bool needs_recovery;
  uint32_t j_inum;
  uint32_t j_blocksize;
  uint32_t j_maxlen;
  uint32_t j_first;
  uint32_t j_start;
  uint32_t j_sequence;
  uint8_t j_uuid[16];
  struct ext4_inode j_inode;
};

struct ext4_fs {
  struct block_device *device;
  uint32_t block_size;
  uint32_t inodes_per_group;
  uint32_t blocks_per_group;
  uint32_t inode_size;
  uint32_t desc_size;
  uint32_t first_data_block;
  uint32_t group_count;
  uint32_t inodes_count;
  uint64_t blocks_count;
  struct ext4_super sb;
  uint8_t sb_raw[1024];
  struct ext4_group_desc *groups;
  struct ext4_journal journal;
};

struct ext4_node {
  struct ext4_fs *fs;
  uint32_t ino;
  struct vfs_node *vnode;
  struct ext4_node *next;
  struct page_cache_readahead ra;
};

static struct ext4_node *node_cache;
static const struct vfs_ops ext4_ops;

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

static int ext4_write_inode(struct ext4_fs *fs, uint32_t ino,
                            const struct ext4_inode *inode);
static uint64_t ext4_bg_block_bitmap(const struct ext4_fs *fs, uint32_t g);
static uint64_t ext4_bg_inode_bitmap(const struct ext4_fs *fs, uint32_t g);
static uint64_t ext4_bg_inode_table(const struct ext4_fs *fs, uint32_t g);
static int ext4_read_bytes(struct ext4_fs *fs, uint64_t offset, void *buffer,
                           size_t size) {
  return block_read_bytes(fs->device, offset, buffer, size);
}

static int ext4_write_bytes(struct ext4_fs *fs, uint64_t offset,
                            const void *buffer, size_t size) {
  return block_write_bytes(fs->device, offset, buffer, size);
}

static int ext4_read_block(struct ext4_fs *fs, uint32_t block, void *buffer) {
  uint64_t offset = (uint64_t)block * fs->block_size;
  int result = ext4_read_bytes(fs, offset, buffer, fs->block_size);

  if (result < 0)
    return result;
  if ((uint32_t)result != fs->block_size)
    return -EIO;
  return 0;
}

static int ext4_write_block(struct ext4_fs *fs, uint32_t block,
                            const void *buffer) {
  uint64_t offset = (uint64_t)block * fs->block_size;
  int result = ext4_write_bytes(fs, offset, buffer, fs->block_size);

  if (result < 0)
    return result;
  if ((uint32_t)result != fs->block_size)
    return -EIO;
  return 0;
}

static int ext4_write_super(struct ext4_fs *fs) {
  uint8_t *raw = fs->sb_raw;
  int result;

  wr_le32(raw + 0, fs->sb.s_inodes_count);
  wr_le32(raw + 4, fs->sb.s_blocks_count);
  wr_le32(raw + 8, fs->sb.s_r_blocks_count);
  wr_le32(raw + 12, fs->sb.s_free_blocks_count);
  wr_le32(raw + 16, fs->sb.s_free_inodes_count);
  wr_le32(raw + 20, fs->sb.s_first_data_block);
  wr_le32(raw + 24, fs->sb.s_log_block_size);
  wr_le32(raw + 28, fs->sb.s_log_frag_size);
  wr_le32(raw + 32, fs->sb.s_blocks_per_group);
  wr_le32(raw + 36, fs->sb.s_frags_per_group);
  wr_le32(raw + 40, fs->sb.s_inodes_per_group);
  wr_le32(raw + 44, fs->sb.s_mtime);
  wr_le32(raw + 48, fs->sb.s_wtime);
  wr_le16(raw + 52, fs->sb.s_mnt_count);
  wr_le16(raw + 54, fs->sb.s_max_mnt_count);
  wr_le16(raw + 56, fs->sb.s_magic);
  wr_le16(raw + 58, fs->sb.s_state);
  wr_le16(raw + 60, fs->sb.s_errors);
  wr_le16(raw + 62, fs->sb.s_minor_rev_level);
  wr_le32(raw + 64, fs->sb.s_lastcheck);
  wr_le32(raw + 68, fs->sb.s_checkinterval);
  wr_le32(raw + 72, fs->sb.s_creator_os);
  wr_le32(raw + 76, fs->sb.s_rev_level);
  wr_le16(raw + 80, fs->sb.s_def_resuid);
  wr_le16(raw + 82, fs->sb.s_def_resgid);
  wr_le32(raw + 84, fs->sb.s_first_ino);
  wr_le16(raw + 88, fs->sb.s_inode_size);
  wr_le16(raw + 90, fs->sb.s_block_group_nr);
  wr_le32(raw + 92, fs->sb.s_feature_compat);
  wr_le32(raw + 96, fs->sb.s_feature_incompat);
  wr_le32(raw + 100, fs->sb.s_feature_ro_compat);
  memcpy(raw + 104, fs->sb.s_uuid, 16);
  memcpy(raw + 120, fs->sb.s_volume_name, 16);
  memcpy(raw + 136, fs->sb.s_last_mounted, 64);
  wr_le32(raw + 200, fs->sb.s_algo_bitmap);
  /* No orphan recovery on this simple ext4 implementation. */
  wr_le32(raw + 232, 0);

  result = ext4_write_bytes(fs, EXT4_SUPER_OFFSET, raw, 1024);
  if (result < 0)
    return result;
  return 0;
}

static int ext4_write_groups(struct ext4_fs *fs) {
  uint32_t desc_bytes = fs->group_count * fs->desc_size;
  uint8_t *raw;
  uint32_t index;
  uint64_t offset;
  int result;

  raw = kmalloc(desc_bytes);
  if (raw == NULL)
    return -ENOMEM;
  offset = (uint64_t)(fs->first_data_block + 1) * fs->block_size;
  result = ext4_read_bytes(fs, offset, raw, desc_bytes);
  if (result < 0)
    memset(raw, 0, desc_bytes);

  for (index = 0; index < fs->group_count; index++) {
    uint8_t *p = raw + (uint64_t)index * fs->desc_size;
    wr_le32(p + 0, fs->groups[index].bg_block_bitmap);
    wr_le32(p + 4, fs->groups[index].bg_inode_bitmap);
    wr_le32(p + 8, fs->groups[index].bg_inode_table);
    wr_le16(p + 12, fs->groups[index].bg_free_blocks_count);
    wr_le16(p + 14, fs->groups[index].bg_free_inodes_count);
    wr_le16(p + 16, fs->groups[index].bg_used_dirs_count);
    wr_le16(p + 18, fs->groups[index].bg_pad);
    if (fs->desc_size >= 64) {
      wr_le32(p + 32, fs->groups[index].bg_block_bitmap_hi);
      wr_le32(p + 36, fs->groups[index].bg_inode_bitmap_hi);
      wr_le32(p + 40, fs->groups[index].bg_inode_table_hi);
      wr_le16(p + 44, fs->groups[index].bg_free_blocks_count_hi);
      wr_le16(p + 46, fs->groups[index].bg_free_inodes_count_hi);
      wr_le16(p + 48, fs->groups[index].bg_used_dirs_count_hi);
      wr_le16(p + 50, fs->groups[index].bg_itable_unused_hi);
    }
  }
  result = ext4_write_bytes(fs, offset, raw, desc_bytes);
  kfree(raw);
  return result < 0 ? result : 0;
}

static int ext4_read_inode(struct ext4_fs *fs, uint32_t ino,
                           struct ext4_inode *inode) {
  uint32_t group;
  uint32_t index;
  uint64_t offset;
  uint8_t *raw;
  uint32_t i;
  int result;

  if (ino == 0 || ino > fs->inodes_count)
    return -ENOENT;
  group = (ino - 1) / fs->inodes_per_group;
  index = (ino - 1) % fs->inodes_per_group;
  if (group >= fs->group_count)
    return -EINVAL;

  raw = kmalloc(fs->inode_size);
  if (raw == NULL)
    return -ENOMEM;
  offset = ext4_bg_inode_table(fs, group) * fs->block_size +
           (uint64_t)index * fs->inode_size;
  result = ext4_read_bytes(fs, offset, raw, fs->inode_size);
  if (result < 0) {
    kfree(raw);
    return result;
  }

  memset(inode, 0, sizeof(*inode));
  inode->i_mode = rd_le16(raw + 0);
  inode->i_uid = rd_le16(raw + 2);
  inode->i_size = rd_le32(raw + 4);
  inode->i_atime = rd_le32(raw + 8);
  inode->i_ctime = rd_le32(raw + 12);
  inode->i_mtime = rd_le32(raw + 16);
  inode->i_dtime = rd_le32(raw + 20);
  inode->i_gid = rd_le16(raw + 24);
  inode->i_links_count = rd_le16(raw + 26);
  inode->i_blocks = rd_le32(raw + 28);
  inode->i_flags = rd_le32(raw + 32);
  inode->i_osd1 = rd_le32(raw + 36);
  for (i = 0; i < EXT4_N_BLOCKS; i++)
    inode->i_block[i] = rd_le32(raw + 40 + i * 4);
  inode->i_generation = rd_le32(raw + 100);
  inode->i_file_acl = rd_le32(raw + 104);
  inode->i_size_high = rd_le32(raw + 108);
  inode->i_obso_faddr = rd_le32(raw + 112);
  if (fs->inode_size > 128) {
    uint32_t extra = fs->inode_size - 128;
    if (extra > sizeof(inode->i_extra))
      extra = sizeof(inode->i_extra);
    memcpy(inode->i_extra, raw + 128, extra);
    inode->i_extra_isize = rd_le16(raw + 128);
    inode->i_checksum_hi = rd_le16(raw + 130);
    inode->i_ctime_extra = rd_le32(raw + 132);
    inode->i_mtime_extra = rd_le32(raw + 136);
    inode->i_atime_extra = rd_le32(raw + 140);
    inode->i_crtime = rd_le32(raw + 144);
    inode->i_crtime_extra = rd_le32(raw + 148);
    inode->i_version_hi = rd_le32(raw + 152);
    inode->i_projid = rd_le32(raw + 156);
  }
  kfree(raw);
  return 0;
}

static int ext4_write_inode(struct ext4_fs *fs, uint32_t ino,
                            const struct ext4_inode *inode) {
  uint32_t group;
  uint32_t index;
  uint64_t offset;
  uint8_t *raw;
  uint32_t i;
  int result;

  if (ino == 0 || ino > fs->inodes_count)
    return -EINVAL;
  group = (ino - 1) / fs->inodes_per_group;
  index = (ino - 1) % fs->inodes_per_group;
  if (group >= fs->group_count)
    return -EINVAL;

  raw = kmalloc(fs->inode_size);
  if (raw == NULL)
    return -ENOMEM;
  offset = ext4_bg_inode_table(fs, group) * fs->block_size +
           (uint64_t)index * fs->inode_size;
  result = ext4_read_bytes(fs, offset, raw, fs->inode_size);
  if (result < 0) {
    memset(raw, 0, fs->inode_size);
  }

  wr_le16(raw + 0, inode->i_mode);
  wr_le16(raw + 2, inode->i_uid);
  wr_le32(raw + 4, inode->i_size);
  wr_le32(raw + 8, inode->i_atime);
  wr_le32(raw + 12, inode->i_ctime);
  wr_le32(raw + 16, inode->i_mtime);
  wr_le32(raw + 20, inode->i_dtime);
  wr_le16(raw + 24, inode->i_gid);
  wr_le16(raw + 26, inode->i_links_count);
  wr_le32(raw + 28, inode->i_blocks);
  wr_le32(raw + 32, inode->i_flags);
  wr_le32(raw + 36, inode->i_osd1);
  for (i = 0; i < EXT4_N_BLOCKS; i++)
    wr_le32(raw + 40 + i * 4, inode->i_block[i]);
  wr_le32(raw + 100, inode->i_generation);
  wr_le32(raw + 104, inode->i_file_acl);
  wr_le32(raw + 108, inode->i_size_high);
  wr_le32(raw + 112, inode->i_obso_faddr);
  if (fs->inode_size > 128) {
    uint32_t extra = fs->inode_size - 128;
    if (extra > sizeof(inode->i_extra))
      extra = sizeof(inode->i_extra);
    memcpy(raw + 128, inode->i_extra, extra);
    if (inode->i_extra_isize != 0)
      wr_le16(raw + 128, inode->i_extra_isize);
  }

  result = ext4_write_bytes(fs, offset, raw, fs->inode_size);
  kfree(raw);
  return result < 0 ? result : 0;
}

static int ext4_alloc_block(struct ext4_fs *fs, uint32_t *out_block) {
  uint8_t *bitmap;
  uint32_t group;

  bitmap = kmalloc(fs->block_size);
  if (bitmap == NULL)
    return -ENOMEM;

  for (group = 0; group < fs->group_count; group++) {
    uint32_t start = group * fs->blocks_per_group + fs->first_data_block;
    uint32_t count = fs->blocks_per_group;
    uint32_t max = fs->blocks_count - fs->first_data_block;
    uint32_t index;
    int result;

    if (start >= fs->blocks_count)
      continue;
    if (group == fs->group_count - 1 && max > group * fs->blocks_per_group)
      count = max - group * fs->blocks_per_group;
    if (fs->groups[group].bg_free_blocks_count == 0)
      continue;

    result =
        ext4_read_block(fs, (uint32_t)ext4_bg_block_bitmap(fs, group), bitmap);
    if (result < 0) {
      kfree(bitmap);
      return result;
    }

    for (index = 0; index < count; index++) {
      uint32_t block = start + index;

      if (block == 0 || block >= fs->blocks_count)
        continue;
      if (ext2_bitmap_test(bitmap, index))
        continue;

      ext2_bitmap_set(bitmap, index);
      result = ext4_write_block(fs, (uint32_t)ext4_bg_block_bitmap(fs, group),
                                bitmap);
      if (result < 0) {
        kfree(bitmap);
        return result;
      }

      fs->groups[group].bg_free_blocks_count--;
      if (fs->sb.s_free_blocks_count > 0)
        fs->sb.s_free_blocks_count--;
      result = ext4_write_groups(fs);
      if (result < 0) {
        kfree(bitmap);
        return result;
      }
      result = ext4_write_super(fs);
      if (result < 0) {
        kfree(bitmap);
        return result;
      }

      /* Zero the new block. */
      memset(bitmap, 0, fs->block_size);
      result = ext4_write_block(fs, block, bitmap);
      kfree(bitmap);
      if (result < 0)
        return result;
      *out_block = block;
      return 0;
    }
  }

  kfree(bitmap);
  return -ENOSPC;
}

static int ext4_free_block(struct ext4_fs *fs, uint32_t block) {
  uint8_t *bitmap;
  uint32_t group;
  uint32_t index;
  int result;

  if (block == 0 || block >= fs->blocks_count)
    return 0;

  if (block < fs->first_data_block)
    return -EINVAL;
  group = (block - fs->first_data_block) / fs->blocks_per_group;
  index = (block - fs->first_data_block) % fs->blocks_per_group;
  if (group >= fs->group_count)
    return -EINVAL;

  bitmap = kmalloc(fs->block_size);
  if (bitmap == NULL)
    return -ENOMEM;

  result =
      ext4_read_block(fs, (uint32_t)ext4_bg_block_bitmap(fs, group), bitmap);
  if (result < 0) {
    kfree(bitmap);
    return result;
  }
  if (!ext2_bitmap_test(bitmap, index)) {
    kfree(bitmap);
    return 0;
  }

  ext2_bitmap_clear(bitmap, index);
  result =
      ext4_write_block(fs, (uint32_t)ext4_bg_block_bitmap(fs, group), bitmap);
  if (result < 0) {
    kfree(bitmap);
    return result;
  }
  kfree(bitmap);

  fs->groups[group].bg_free_blocks_count++;
  fs->sb.s_free_blocks_count++;
  result = ext4_write_groups(fs);
  if (result < 0)
    return result;
  return ext4_write_super(fs);
}

static int ext4_alloc_inode(struct ext4_fs *fs, bool directory,
                            uint32_t *out_ino) {
  uint8_t *bitmap;
  uint32_t group;

  bitmap = kmalloc(fs->block_size);
  if (bitmap == NULL)
    return -ENOMEM;

  for (group = 0; group < fs->group_count; group++) {
    uint32_t index;
    int result;

    if (fs->groups[group].bg_free_inodes_count == 0)
      continue;

    result =
        ext4_read_block(fs, (uint32_t)ext4_bg_inode_bitmap(fs, group), bitmap);
    if (result < 0) {
      kfree(bitmap);
      return result;
    }

    for (index = 0; index < fs->inodes_per_group; index++) {
      uint32_t ino = group * fs->inodes_per_group + index + 1;

      if (ino == 0 || ino > fs->inodes_count)
        continue;
      if (ext2_bitmap_test(bitmap, index))
        continue;

      ext2_bitmap_set(bitmap, index);
      result = ext4_write_block(fs, (uint32_t)ext4_bg_inode_bitmap(fs, group),
                                bitmap);
      if (result < 0) {
        kfree(bitmap);
        return result;
      }

      fs->groups[group].bg_free_inodes_count--;
      if (directory)
        fs->groups[group].bg_used_dirs_count++;
      if (fs->sb.s_free_inodes_count > 0)
        fs->sb.s_free_inodes_count--;
      result = ext4_write_groups(fs);
      if (result < 0) {
        kfree(bitmap);
        return result;
      }
      result = ext4_write_super(fs);
      kfree(bitmap);
      if (result < 0)
        return result;
      *out_ino = ino;
      return 0;
    }
  }

  kfree(bitmap);
  return -ENOSPC;
}

static int ext4_free_inode(struct ext4_fs *fs, uint32_t ino, bool directory) {
  uint8_t *bitmap;
  uint32_t group;
  uint32_t index;
  int result;

  if (ino == 0 || ino > fs->inodes_count)
    return -EINVAL;

  group = (ino - 1) / fs->inodes_per_group;
  index = (ino - 1) % fs->inodes_per_group;
  if (group >= fs->group_count)
    return -EINVAL;

  bitmap = kmalloc(fs->block_size);
  if (bitmap == NULL)
    return -ENOMEM;

  result =
      ext4_read_block(fs, (uint32_t)ext4_bg_inode_bitmap(fs, group), bitmap);
  if (result < 0) {
    kfree(bitmap);
    return result;
  }
  if (!ext2_bitmap_test(bitmap, index)) {
    kfree(bitmap);
    return 0;
  }

  ext2_bitmap_clear(bitmap, index);
  result =
      ext4_write_block(fs, (uint32_t)ext4_bg_inode_bitmap(fs, group), bitmap);
  kfree(bitmap);
  if (result < 0)
    return result;

  fs->groups[group].bg_free_inodes_count++;
  if (directory && fs->groups[group].bg_used_dirs_count > 0)
    fs->groups[group].bg_used_dirs_count--;
  fs->sb.s_free_inodes_count++;
  result = ext4_write_groups(fs);
  if (result < 0)
    return result;
  return ext4_write_super(fs);
}

static uint32_t ext4_ptrs_per_block(struct ext4_fs *fs) {
  return fs->block_size / 4;
}

static uint32_t ext4_get_u32(const uint8_t *buf, uint32_t index) {
  return rd_le32(buf + index * 4);
}

static void ext4_set_u32(uint8_t *buf, uint32_t index, uint32_t value) {
  wr_le32(buf + index * 4, value);
}

static void ext4_ext_hdr_read(struct ext4_extent_header *h, const uint8_t *p) {
  h->eh_magic = rd_le16(p);
  h->eh_entries = rd_le16(p + 2);
  h->eh_max = rd_le16(p + 4);
  h->eh_depth = rd_le16(p + 6);
  h->eh_generation = rd_le32(p + 8);
}
static void ext4_ext_hdr_write(uint8_t *p, const struct ext4_extent_header *h) {
  wr_le16(p, h->eh_magic);
  wr_le16(p + 2, h->eh_entries);
  wr_le16(p + 4, h->eh_max);
  wr_le16(p + 6, h->eh_depth);
  wr_le32(p + 8, h->eh_generation);
}
static void ext4_ext_read(struct ext4_extent *e, const uint8_t *p) {
  e->ee_block = rd_le32(p);
  e->ee_len = rd_le16(p + 4);
  e->ee_start_hi = rd_le16(p + 6);
  e->ee_start_lo = rd_le32(p + 8);
}
static void ext4_ext_write(uint8_t *p, const struct ext4_extent *e) {
  wr_le32(p, e->ee_block);
  wr_le16(p + 4, e->ee_len);
  wr_le16(p + 6, e->ee_start_hi);
  wr_le32(p + 8, e->ee_start_lo);
}
static uint64_t ext4_ext_pblock(const struct ext4_extent *e) {
  return ((uint64_t)e->ee_start_hi << 32) | e->ee_start_lo;
}
static uint16_t ext4_ext_len(const struct ext4_extent *e) {
  return (e->ee_len > 32768) ? (uint16_t)(e->ee_len - 32768) : e->ee_len;
}
static void ext4_ext_set_pblock(struct ext4_extent *e, uint64_t pb) {
  e->ee_start_lo = (uint32_t)pb;
  e->ee_start_hi = (uint16_t)(pb >> 32);
}

static int ext4_ext_get_block(struct ext4_fs *fs, struct ext4_inode *inode,
                              uint32_t ino, uint32_t lblock, bool create,
                              uint32_t *out_block) {
  struct ext4_extent_header hdr;
  uint32_t i;
  int result;
  (void)ino;
  *out_block = 0;
  ext4_ext_hdr_read(&hdr, (const uint8_t *)inode->i_block);
  if (hdr.eh_magic != 0xF30A)
    return -EINVAL;
  if (hdr.eh_depth == 0) {
    struct ext4_extent ex;
    for (i = 0; i < hdr.eh_entries && i < hdr.eh_max; i++) {
      uint8_t *ep = (uint8_t *)inode->i_block + 12 + i * 12;
      ext4_ext_read(&ex, ep);
      uint32_t len = ext4_ext_len(&ex);
      if (len == 0)
        continue;
      if (lblock >= ex.ee_block && lblock < ex.ee_block + len) {
        *out_block = (uint32_t)(ext4_ext_pblock(&ex) + (lblock - ex.ee_block));
        return 0;
      }
    }
    if (!create)
      return 0;
    /* extend last if contiguous */
    if (hdr.eh_entries > 0) {
      uint8_t *ep = (uint8_t *)inode->i_block + 12 + (hdr.eh_entries - 1) * 12;
      struct ext4_extent last;
      ext4_ext_read(&last, ep);
      uint32_t len = ext4_ext_len(&last);
      if (lblock == last.ee_block + len && len < 32768) {
        uint32_t got = 0;
        result = ext4_alloc_block(fs, &got);
        if (result < 0)
          return result;
        if ((uint64_t)got == ext4_ext_pblock(&last) + len) {
          last.ee_len = (uint16_t)(len + 1);
          ext4_ext_write(ep, &last);
          inode->i_blocks += fs->block_size / 512;
          *out_block = got;
          return 0;
        }
        ext4_free_block(fs, got);
      }
    }
    if (hdr.eh_entries >= hdr.eh_max)
      return -ENOSPC;
    {
      uint32_t got = 0;
      struct ext4_extent ne;
      uint8_t *ep;
      result = ext4_alloc_block(fs, &got);
      if (result < 0)
        return result;
      memset(&ne, 0, sizeof(ne));
      ne.ee_block = lblock;
      ne.ee_len = 1;
      ext4_ext_set_pblock(&ne, got);
      ep = (uint8_t *)inode->i_block + 12 + hdr.eh_entries * 12;
      ext4_ext_write(ep, &ne);
      hdr.eh_entries++;
      ext4_ext_hdr_write((uint8_t *)inode->i_block, &hdr);
      inode->i_blocks += fs->block_size / 512;
      *out_block = got;
      return 0;
    }
  }
  if (hdr.eh_depth == 1) {
    int found = -1;
    uint64_t leaf_block = 0;
    uint8_t *leaf;
    struct ext4_extent_header lhdr;
    for (i = 0; i < hdr.eh_entries && i < hdr.eh_max; i++) {
      const uint8_t *ip = (const uint8_t *)inode->i_block + 12 + i * 12;
      uint32_t ei_block = rd_le32(ip);
      uint32_t ei_leaf_lo = rd_le32(ip + 4);
      uint16_t ei_leaf_hi = rd_le16(ip + 8);
      if (lblock >= ei_block) {
        found = (int)i;
        leaf_block = ((uint64_t)ei_leaf_hi << 32) | ei_leaf_lo;
      }
    }
    if (found < 0)
      return create ? -ENOSPC : 0;
    leaf = kmalloc(fs->block_size);
    if (!leaf)
      return -ENOMEM;
    result = ext4_read_block(fs, (uint32_t)leaf_block, leaf);
    if (result < 0) {
      kfree(leaf);
      return result;
    }
    ext4_ext_hdr_read(&lhdr, leaf);
    if (lhdr.eh_magic != 0xF30A || lhdr.eh_depth != 0) {
      kfree(leaf);
      return -EIO;
    }
    for (i = 0; i < lhdr.eh_entries && i < lhdr.eh_max; i++) {
      struct ext4_extent ex;
      uint8_t *ep = leaf + 12 + i * 12;
      ext4_ext_read(&ex, ep);
      uint32_t len = ext4_ext_len(&ex);
      if (len == 0)
        continue;
      if (lblock >= ex.ee_block && lblock < ex.ee_block + len) {
        *out_block = (uint32_t)(ext4_ext_pblock(&ex) + (lblock - ex.ee_block));
        kfree(leaf);
        return 0;
      }
    }
    if (!create) {
      kfree(leaf);
      return 0;
    }
    if (lhdr.eh_entries > 0) {
      uint8_t *ep = leaf + 12 + (lhdr.eh_entries - 1) * 12;
      struct ext4_extent last;
      ext4_ext_read(&last, ep);
      uint32_t len = ext4_ext_len(&last);
      if (lblock == last.ee_block + len && len < 32768) {
        uint32_t got = 0;
        result = ext4_alloc_block(fs, &got);
        if (result < 0) {
          kfree(leaf);
          return result;
        }
        if ((uint64_t)got == ext4_ext_pblock(&last) + len) {
          last.ee_len = (uint16_t)(len + 1);
          ext4_ext_write(ep, &last);
          inode->i_blocks += fs->block_size / 512;
          result = ext4_write_block(fs, (uint32_t)leaf_block, leaf);
          if (result < 0) {
            kfree(leaf);
            return result;
          }
          *out_block = got;
          kfree(leaf);
          return 0;
        }
        ext4_free_block(fs, got);
      }
    }
    if (lhdr.eh_entries >= lhdr.eh_max) {
      kfree(leaf);
      return -ENOSPC;
    }
    {
      uint32_t got = 0;
      struct ext4_extent ne;
      uint8_t *ep;
      result = ext4_alloc_block(fs, &got);
      if (result < 0) {
        kfree(leaf);
        return result;
      }
      memset(&ne, 0, sizeof(ne));
      ne.ee_block = lblock;
      ne.ee_len = 1;
      ext4_ext_set_pblock(&ne, got);
      ep = leaf + 12 + lhdr.eh_entries * 12;
      ext4_ext_write(ep, &ne);
      lhdr.eh_entries++;
      ext4_ext_hdr_write(leaf, &lhdr);
      inode->i_blocks += fs->block_size / 512;
      result = ext4_write_block(fs, (uint32_t)leaf_block, leaf);
      if (result < 0) {
        kfree(leaf);
        return result;
      }
      *out_block = got;
      kfree(leaf);
      return 0;
    }
  }
  return create ? -ENOSPC : 0;
}

static int ext4_get_block(struct ext4_fs *fs, struct ext4_inode *inode,
                          uint32_t ino, uint32_t lblock, bool create,
                          uint32_t *out_block) {
  uint32_t ptrs;
  uint8_t *buf = NULL;
  int result;

  *out_block = 0;
  if (inode->i_flags & EXT4_EXTENTS_FL) {
    result = ext4_ext_get_block(fs, inode, ino, lblock, create, out_block);
    if (result == 0 && create && *out_block != 0) {
      int wr = ext4_write_inode(fs, ino, inode);
      if (wr < 0)
        return wr;
    }
    return result;
  }

  if (lblock < EXT4_NDIR_BLOCKS) {
    if (inode->i_block[lblock] != 0) {
      *out_block = inode->i_block[lblock];
      return 0;
    }
    if (!create)
      return 0;
    result = ext4_alloc_block(fs, out_block);
    if (result < 0)
      return result;
    inode->i_block[lblock] = *out_block;
    inode->i_blocks += fs->block_size / 512;
    return ext4_write_inode(fs, ino, inode);
  }

  lblock -= EXT4_NDIR_BLOCKS;
  ptrs = ext4_ptrs_per_block(fs);
  if (lblock < ptrs) {
    uint32_t ind = inode->i_block[EXT4_IND_BLOCK];
    buf = kmalloc(fs->block_size);
    if (buf == NULL)
      return -ENOMEM;
    if (ind == 0) {
      if (!create) {
        kfree(buf);
        return 0;
      }
      result = ext4_alloc_block(fs, &ind);
      if (result < 0) {
        kfree(buf);
        return result;
      }
      inode->i_block[EXT4_IND_BLOCK] = ind;
      inode->i_blocks += fs->block_size / 512;
      result = ext4_write_inode(fs, ino, inode);
      if (result < 0) {
        kfree(buf);
        return result;
      }
    }
    result = ext4_read_block(fs, ind, buf);
    if (result < 0) {
      kfree(buf);
      return result;
    }
    *out_block = ext4_get_u32(buf, lblock);
    if (*out_block == 0) {
      if (!create) {
        kfree(buf);
        return 0;
      }
      result = ext4_alloc_block(fs, out_block);
      if (result < 0) {
        kfree(buf);
        return result;
      }
      ext4_set_u32(buf, lblock, *out_block);
      result = ext4_write_block(fs, ind, buf);
      if (result < 0) {
        kfree(buf);
        return result;
      }
      inode->i_blocks += fs->block_size / 512;
      result = ext4_write_inode(fs, ino, inode);
      if (result < 0) {
        kfree(buf);
        return result;
      }
    }
    kfree(buf);
    return 0;
  }

  /* dind/tind not handled in this minimal path */
  return -ENOSPC;
}

static int ext4_free_inode_blocks(struct ext4_fs *fs, struct ext4_inode *inode,
                                  uint32_t ino) {
  uint32_t ptrs = ext4_ptrs_per_block(fs);
  uint8_t *buf = NULL;
  uint32_t i;
  int result;

  if (ptrs == 0)
    return -EIO;

  if (inode->i_flags & EXT4_EXTENTS_FL) {
    struct ext4_extent_header hdr;
    ext4_ext_hdr_read(&hdr, (const uint8_t *)inode->i_block);
    if (hdr.eh_magic == 0xF30A && hdr.eh_depth == 0) {
      for (i = 0; i < hdr.eh_entries && i < hdr.eh_max; i++) {
        struct ext4_extent ex;
        ext4_ext_read(&ex, (const uint8_t *)inode->i_block + 12 + i * 12);
        uint32_t len = ext4_ext_len(&ex);
        uint64_t pb = ext4_ext_pblock(&ex);
        for (uint32_t j = 0; j < len; j++) {
          result = ext4_free_block(fs, (uint32_t)(pb + j));
          if (result < 0)
            return result;
        }
      }
    } else if (hdr.eh_magic == 0xF30A && hdr.eh_depth == 1) {
      for (i = 0; i < hdr.eh_entries && i < hdr.eh_max; i++) {
        const uint8_t *ip = (const uint8_t *)inode->i_block + 12 + i * 12;
        uint64_t leaf_block =
            ((uint64_t)rd_le16(ip + 8) << 32) | rd_le32(ip + 4);
        uint8_t *leaf = kmalloc(fs->block_size);
        if (!leaf)
          return -ENOMEM;
        result = ext4_read_block(fs, (uint32_t)leaf_block, leaf);
        if (result < 0) {
          kfree(leaf);
          return result;
        }
        struct ext4_extent_header lhdr;
        ext4_ext_hdr_read(&lhdr, leaf);
        if (lhdr.eh_magic == 0xF30A) {
          for (uint32_t k = 0; k < lhdr.eh_entries && k < lhdr.eh_max; k++) {
            struct ext4_extent ex;
            ext4_ext_read(&ex, leaf + 12 + k * 12);
            uint32_t len = ext4_ext_len(&ex);
            uint64_t pb = ext4_ext_pblock(&ex);
            for (uint32_t j = 0; j < len; j++) {
              result = ext4_free_block(fs, (uint32_t)(pb + j));
              if (result < 0) {
                kfree(leaf);
                return result;
              }
            }
          }
        }
        kfree(leaf);
        result = ext4_free_block(fs, (uint32_t)leaf_block);
        if (result < 0)
          return result;
      }
    }
    memset(inode->i_block, 0, sizeof(inode->i_block));
    /* reinit empty extent header */
    {
      struct ext4_extent_header nh;
      memset(&nh, 0, sizeof(nh));
      nh.eh_magic = 0xF30A;
      nh.eh_max = (sizeof(inode->i_block) - 12) / 12;
      nh.eh_depth = 0;
      nh.eh_entries = 0;
      ext4_ext_hdr_write((uint8_t *)inode->i_block, &nh);
    }
    inode->i_blocks = 0;
    inode->i_size = 0;
    inode->i_size_high = 0;
    return ext4_write_inode(fs, ino, inode);
  }

  for (i = 0; i < EXT4_NDIR_BLOCKS; i++) {
    if (inode->i_block[i] != 0) {
      result = ext4_free_block(fs, inode->i_block[i]);
      if (result < 0)
        return result;
      inode->i_block[i] = 0;
    }
  }

  if (inode->i_block[EXT4_IND_BLOCK] != 0) {
    buf = kmalloc(fs->block_size);
    if (buf == NULL)
      return -ENOMEM;
    result = ext4_read_block(fs, inode->i_block[EXT4_IND_BLOCK], buf);
    if (result < 0) {
      kfree(buf);
      return result;
    }
    for (i = 0; i < ptrs; i++) {
      uint32_t block = ext4_get_u32(buf, i);

      if (block != 0) {
        result = ext4_free_block(fs, block);
        if (result < 0) {
          kfree(buf);
          return result;
        }
      }
    }
    kfree(buf);
    result = ext4_free_block(fs, inode->i_block[EXT4_IND_BLOCK]);
    if (result < 0)
      return result;
    inode->i_block[EXT4_IND_BLOCK] = 0;
  }

  if (inode->i_block[EXT4_DIND_BLOCK] != 0) {
    uint32_t j;

    buf = kmalloc(fs->block_size);
    if (buf == NULL)
      return -ENOMEM;
    result = ext4_read_block(fs, inode->i_block[EXT4_DIND_BLOCK], buf);
    if (result < 0) {
      kfree(buf);
      return result;
    }
    /* Copy first-level entries to a temp buffer on heap. */
    {
      uint8_t *l1 = kmalloc(fs->block_size);

      if (l1 == NULL) {
        kfree(buf);
        return -ENOMEM;
      }
      memcpy(l1, buf, fs->block_size);
      for (i = 0; i < ptrs; i++) {
        uint32_t ind_block = ext4_get_u32(l1, i);

        if (ind_block == 0)
          continue;
        result = ext4_read_block(fs, ind_block, buf);
        if (result < 0) {
          kfree(l1);
          kfree(buf);
          return result;
        }
        for (j = 0; j < ptrs; j++) {
          uint32_t block = ext4_get_u32(buf, j);

          if (block != 0) {
            result = ext4_free_block(fs, block);
            if (result < 0) {
              kfree(l1);
              kfree(buf);
              return result;
            }
          }
        }
        result = ext4_free_block(fs, ind_block);
        if (result < 0) {
          kfree(l1);
          kfree(buf);
          return result;
        }
      }
      kfree(l1);
    }
    kfree(buf);
    result = ext4_free_block(fs, inode->i_block[EXT4_DIND_BLOCK]);
    if (result < 0)
      return result;
    inode->i_block[EXT4_DIND_BLOCK] = 0;
  }

  inode->i_blocks = 0;
  inode->i_size = 0;
  return ext4_write_inode(fs, ino, inode);
}

static int ext4_inode_read(struct ext4_fs *fs, struct ext4_inode *inode,
                           uint32_t ino, void *buffer, size_t size,
                           size_t offset) {
  uint8_t *out = (uint8_t *)buffer;
  uint8_t *block_buf;
  size_t done = 0;

  if (offset >= inode->i_size)
    return 0;
  if (size > inode->i_size - offset)
    size = inode->i_size - offset;
  if (size == 0)
    return 0;

  block_buf = kmalloc(fs->block_size);
  if (block_buf == NULL)
    return -ENOMEM;

  while (done < size) {
    uint32_t lblock = (uint32_t)((offset + done) / fs->block_size);
    size_t within = (size_t)((offset + done) % fs->block_size);
    size_t chunk = fs->block_size - within;
    uint32_t pblock = 0;
    int result;

    if (chunk > size - done)
      chunk = size - done;

    result = ext4_get_block(fs, inode, ino, lblock, false, &pblock);
    if (result < 0) {
      kfree(block_buf);
      return result;
    }

    if (pblock == 0) {
      memset(out + done, 0, chunk);
    } else {
      result = ext4_read_block(fs, pblock, block_buf);
      if (result < 0) {
        kfree(block_buf);
        return result;
      }
      memcpy(out + done, block_buf + within, chunk);
    }
    done += chunk;
  }

  kfree(block_buf);
  return (int)done;
}

static int ext4_inode_write(struct ext4_fs *fs, struct ext4_inode *inode,
                            uint32_t ino, const void *buffer, size_t size,
                            size_t offset) {
  const uint8_t *in = (const uint8_t *)buffer;
  uint8_t *block_buf;
  size_t done = 0;

  if (size == 0)
    return 0;

  block_buf = kmalloc(fs->block_size);
  if (block_buf == NULL)
    return -ENOMEM;

  while (done < size) {
    uint32_t lblock = (uint32_t)((offset + done) / fs->block_size);
    size_t within = (size_t)((offset + done) % fs->block_size);
    size_t chunk = fs->block_size - within;
    uint32_t pblock = 0;
    int result;

    if (chunk > size - done)
      chunk = size - done;

    result = ext4_get_block(fs, inode, ino, lblock, true, &pblock);
    if (result < 0) {
      kfree(block_buf);
      return result;
    }
    if (pblock == 0) {
      kfree(block_buf);
      return -EIO;
    }

    if (within != 0 || chunk != fs->block_size) {
      result = ext4_read_block(fs, pblock, block_buf);
      if (result < 0) {
        kfree(block_buf);
        return result;
      }
    }
    memcpy(block_buf + within, in + done, chunk);
    result = ext4_write_block(fs, pblock, block_buf);
    if (result < 0) {
      kfree(block_buf);
      return result;
    }

    done += chunk;
  }

  kfree(block_buf);

  if (offset + done > inode->i_size)
    inode->i_size = (uint32_t)(offset + done);
  /* mtime/ctime not tracked; keep zero-safe. */
  return ext4_write_inode(fs, ino, inode) < 0 ? -EIO : (int)done;
}

static int ext4_ext_truncate_array(struct ext4_fs *fs, uint8_t *base,
                                   struct ext4_extent_header *hdr,
                                   uint32_t first_free,
                                   uint64_t *freed_blocks) {
  uint32_t entries = hdr->eh_entries;
  uint32_t out = 0;
  uint32_t i;

  for (i = 0; i < entries; i++) {
    uint8_t *src = base + 12 + i * 12;
    struct ext4_extent ex;
    uint32_t len;
    uint64_t start;
    uint64_t end;
    uint32_t j;
    int result;

    ext4_ext_read(&ex, src);
    len = ext4_ext_len(&ex);
    if (len == 0)
      continue;
    start = ex.ee_block;
    end = start + len;
    if (end <= first_free) {
      if (out != i)
        memmove(base + 12 + out * 12, src, 12);
      out++;
      continue;
    }
    if (start >= first_free) {
      for (j = 0; j < len; j++) {
        result = ext4_free_block(fs, (uint32_t)(ext4_ext_pblock(&ex) + j));
        if (result < 0)
          return result;
      }
      *freed_blocks += len;
      continue;
    }
    {
      uint32_t keep = (uint32_t)(first_free - start);
      uint32_t drop = len - keep;

      for (j = 0; j < drop; j++) {
        result =
            ext4_free_block(fs, (uint32_t)(ext4_ext_pblock(&ex) + keep + j));
        if (result < 0)
          return result;
      }
      ex.ee_len = (uint16_t)keep;
      ext4_ext_write(base + 12 + out * 12, &ex);
      out++;
      *freed_blocks += drop;
    }
  }
  for (i = out; i < entries; i++)
    memset(base + 12 + i * 12, 0, 12);
  hdr->eh_entries = (uint16_t)out;
  ext4_ext_hdr_write(base, hdr);
  return 0;
}

static int ext4_ext_truncate(struct ext4_fs *fs, struct ext4_inode *inode,
                             uint32_t first_free, uint64_t *freed_blocks) {
  uint8_t *root = (uint8_t *)inode->i_block;
  struct ext4_extent_header hdr;
  int result;

  ext4_ext_hdr_read(&hdr, root);
  if (hdr.eh_magic != 0xF30A)
    return -EINVAL;
  if (hdr.eh_depth == 0)
    return ext4_ext_truncate_array(fs, root, &hdr, first_free, freed_blocks);
  if (hdr.eh_depth != 1)
    return -ENOSYS;
  {
    uint32_t entries = hdr.eh_entries;
    uint32_t out = 0;
    uint32_t i;
    uint8_t *leaf = kmalloc(fs->block_size);

    if (leaf == NULL)
      return -ENOMEM;
    for (i = 0; i < entries && i < hdr.eh_max; i++) {
      uint8_t *idx = root + 12 + i * 12;
      uint32_t leaf_lo = rd_le32(idx + 4);
      uint16_t leaf_hi = rd_le16(idx + 8);
      uint64_t leaf_block = ((uint64_t)leaf_hi << 32) | leaf_lo;
      struct ext4_extent_header lhdr;

      result = ext4_read_block(fs, (uint32_t)leaf_block, leaf);
      if (result < 0) {
        kfree(leaf);
        return result;
      }
      ext4_ext_hdr_read(&lhdr, leaf);
      if (lhdr.eh_magic != 0xF30A || lhdr.eh_depth != 0) {
        kfree(leaf);
        return -EIO;
      }
      result =
          ext4_ext_truncate_array(fs, leaf, &lhdr, first_free, freed_blocks);
      if (result < 0) {
        kfree(leaf);
        return result;
      }
      if (lhdr.eh_entries == 0) {
        result = ext4_free_block(fs, (uint32_t)leaf_block);
        if (result < 0) {
          kfree(leaf);
          return result;
        }
        *freed_blocks += 1;
      } else {
        result = ext4_write_block(fs, (uint32_t)leaf_block, leaf);
        if (result < 0) {
          kfree(leaf);
          return result;
        }
        if (out != i)
          memmove(root + 12 + out * 12, idx, 12);
        out++;
      }
    }
    for (i = out; i < entries; i++)
      memset(root + 12 + i * 12, 0, 12);
    hdr.eh_entries = (uint16_t)out;
    ext4_ext_hdr_write(root, &hdr);
    kfree(leaf);
  }
  return 0;
}

static int ext4_truncate_inode(struct ext4_fs *fs, struct ext4_inode *inode,
                               uint32_t ino, uint32_t new_size) {
  uint32_t old_size = inode->i_size;
  uint8_t *buf = NULL;
  int result;

  if (new_size == old_size) {
    uint32_t now = time_now();

    if (now != 0) {
      inode->i_mtime = now;
      inode->i_ctime = now;
      (void)ext4_write_inode(fs, ino, inode);
    }
    return 0;
  }

  buf = kmalloc(fs->block_size);
  if (buf == NULL)
    return -ENOMEM;

  if (new_size < old_size) {
    uint32_t first_free;
    uint32_t old_last;
    uint32_t lblock;
    uint32_t ptrs = ext4_ptrs_per_block(fs);

    if (ptrs == 0)
      return -EIO;

    /* Zero tail of the last kept block. */
    if ((new_size % fs->block_size) != 0) {
      uint32_t pblock = 0;
      uint32_t keep_lblock = new_size / fs->block_size;
      size_t within = new_size % fs->block_size;

      result = ext4_get_block(fs, inode, ino, keep_lblock, false, &pblock);
      if (result < 0) {
        kfree(buf);
        return result;
      }
      if (pblock != 0) {
        result = ext4_read_block(fs, pblock, buf);
        if (result < 0) {
          kfree(buf);
          return result;
        }
        memset(buf + within, 0, fs->block_size - within);
        result = ext4_write_block(fs, pblock, buf);
        if (result < 0) {
          kfree(buf);
          return result;
        }
      }
    }

    first_free = (new_size + fs->block_size - 1) / fs->block_size;
    old_last = (old_size + fs->block_size - 1) / fs->block_size;

    if ((inode->i_flags & EXT4_EXTENTS_FL) != 0) {
      uint64_t freed_blocks = 0;
      uint64_t freed_units;

      result = ext4_ext_truncate(fs, inode, first_free, &freed_blocks);
      if (result < 0) {
        kfree(buf);
        return result;
      }
      freed_units = freed_blocks * (uint64_t)(fs->block_size / 512);
      if ((uint64_t)inode->i_blocks > freed_units)
        inode->i_blocks -= (uint32_t)freed_units;
      else
        inode->i_blocks = 0;
    } else {
      for (lblock = first_free; lblock < old_last; lblock++) {
        uint32_t pblock = 0;

        result = ext4_get_block(fs, inode, ino, lblock, false, &pblock);
        if (result < 0) {
          kfree(buf);
          return result;
        }
        if (pblock == 0)
          continue;

        result = ext4_free_block(fs, pblock);
        if (result < 0) {
          kfree(buf);
          return result;
        }

        /* Clear pointer. */
        if (lblock < EXT4_NDIR_BLOCKS) {
          inode->i_block[lblock] = 0;
        } else {
          uint32_t idx = lblock - EXT4_NDIR_BLOCKS;

          if (idx < ptrs) {
            uint32_t ind = inode->i_block[EXT4_IND_BLOCK];

            if (ind != 0) {
              result = ext4_read_block(fs, ind, buf);
              if (result < 0) {
                kfree(buf);
                return result;
              }
              ext4_set_u32(buf, idx, 0);
              result = ext4_write_block(fs, ind, buf);
              if (result < 0) {
                kfree(buf);
                return result;
              }
            }
          } else {
            uint32_t dind = inode->i_block[EXT4_DIND_BLOCK];
            uint32_t idx2 = idx - ptrs;
            uint32_t ind_index = idx2 / ptrs;
            uint32_t entry_index = idx2 % ptrs;

            if (dind != 0) {
              uint32_t ind_block = 0;

              result = ext4_read_block(fs, dind, buf);
              if (result < 0) {
                kfree(buf);
                return result;
              }
              ind_block = ext4_get_u32(buf, ind_index);
              if (ind_block != 0) {
                result = ext4_read_block(fs, ind_block, buf);
                if (result < 0) {
                  kfree(buf);
                  return result;
                }
                ext4_set_u32(buf, entry_index, 0);
                result = ext4_write_block(fs, ind_block, buf);
                if (result < 0) {
                  kfree(buf);
                  return result;
                }
              }
            }
          }
        }

        if (inode->i_blocks >= fs->block_size / 512)
          inode->i_blocks -= fs->block_size / 512;
        else
          inode->i_blocks = 0;
      }

      /* Free indirect blocks if they became empty. */
      if (inode->i_block[EXT4_IND_BLOCK] != 0) {
        bool empty = true;
        uint32_t i;

        result = ext4_read_block(fs, inode->i_block[EXT4_IND_BLOCK], buf);
        if (result < 0) {
          kfree(buf);
          return result;
        }
        for (i = 0; i < ptrs; i++) {
          if (ext4_get_u32(buf, i) != 0) {
            empty = false;
            break;
          }
        }
        if (empty) {
          result = ext4_free_block(fs, inode->i_block[EXT4_IND_BLOCK]);
          if (result < 0) {
            kfree(buf);
            return result;
          }
          inode->i_block[EXT4_IND_BLOCK] = 0;
          if (inode->i_blocks >= fs->block_size / 512)
            inode->i_blocks -= fs->block_size / 512;
        }
      }

      if (inode->i_block[EXT4_DIND_BLOCK] != 0) {
        bool dind_empty = true;
        uint32_t i;
        uint8_t *l1 = kmalloc(fs->block_size);

        if (l1 == NULL) {
          kfree(buf);
          return -ENOMEM;
        }
        result = ext4_read_block(fs, inode->i_block[EXT4_DIND_BLOCK], l1);
        if (result < 0) {
          kfree(l1);
          kfree(buf);
          return result;
        }
        for (i = 0; i < ptrs; i++) {
          uint32_t ind_block = ext4_get_u32(l1, i);
          bool ind_empty = true;
          uint32_t j;

          if (ind_block == 0)
            continue;
          result = ext4_read_block(fs, ind_block, buf);
          if (result < 0) {
            kfree(l1);
            kfree(buf);
            return result;
          }
          for (j = 0; j < ptrs; j++) {
            if (ext4_get_u32(buf, j) != 0) {
              ind_empty = false;
              break;
            }
          }
          if (ind_empty) {
            result = ext4_free_block(fs, ind_block);
            if (result < 0) {
              kfree(l1);
              kfree(buf);
              return result;
            }
            ext4_set_u32(l1, i, 0);
            if (inode->i_blocks >= fs->block_size / 512)
              inode->i_blocks -= fs->block_size / 512;
          } else {
            dind_empty = false;
          }
        }
        if (dind_empty) {
          /* recheck all zero */
          dind_empty = true;
          for (i = 0; i < ptrs; i++) {
            if (ext4_get_u32(l1, i) != 0) {
              dind_empty = false;
              break;
            }
          }
        }
        if (dind_empty) {
          result = ext4_write_block(fs, inode->i_block[EXT4_DIND_BLOCK], l1);
          (void)result;
          result = ext4_free_block(fs, inode->i_block[EXT4_DIND_BLOCK]);
          if (result < 0) {
            kfree(l1);
            kfree(buf);
            return result;
          }
          inode->i_block[EXT4_DIND_BLOCK] = 0;
          if (inode->i_blocks >= fs->block_size / 512)
            inode->i_blocks -= fs->block_size / 512;
        } else {
          result = ext4_write_block(fs, inode->i_block[EXT4_DIND_BLOCK], l1);
          if (result < 0) {
            kfree(l1);
            kfree(buf);
            return result;
          }
        }
        kfree(l1);
      }
    }
  } else {
    uint32_t pos = old_size;

    /* Zero the tail of the old last block, if any. */
    if ((old_size % fs->block_size) != 0) {
      uint32_t lblock = old_size / fs->block_size;
      uint32_t pblock = 0;
      size_t within = old_size % fs->block_size;
      size_t chunk = fs->block_size - within;

      if (old_size + chunk > new_size)
        chunk = (size_t)(new_size - old_size);

      result = ext4_get_block(fs, inode, ino, lblock, true, &pblock);
      if (result < 0) {
        kfree(buf);
        return result;
      }
      if (pblock == 0) {
        kfree(buf);
        return -EIO;
      }
      result = ext4_read_block(fs, pblock, buf);
      if (result < 0) {
        kfree(buf);
        return result;
      }
      memset(buf + within, 0, chunk);
      result = ext4_write_block(fs, pblock, buf);
      if (result < 0) {
        kfree(buf);
        return result;
      }
      pos = old_size + (uint32_t)chunk;
    }

    /* Ensure remaining new blocks exist (allocated zeroed by ext4_alloc_block).
     */
    while (pos < new_size) {
      uint32_t lblock = pos / fs->block_size;
      uint32_t pblock = 0;
      size_t within = pos % fs->block_size;
      size_t chunk = fs->block_size - within;

      if (pos + chunk > new_size)
        chunk = (size_t)(new_size - pos);

      result = ext4_get_block(fs, inode, ino, lblock, true, &pblock);
      if (result < 0) {
        kfree(buf);
        return result;
      }
      if (pblock == 0) {
        kfree(buf);
        return -EIO;
      }

      /* For a partial block not at old_size boundary (hole case), zero it. */
      if (within != 0 || chunk != fs->block_size) {
        /* Block was newly allocated (zeroed) or existed; to be safe for
         * holes in existing sparse blocks, zero the requested range. */
        result = ext4_read_block(fs, pblock, buf);
        if (result < 0) {
          kfree(buf);
          return result;
        }
        memset(buf + within, 0, chunk);
        result = ext4_write_block(fs, pblock, buf);
        if (result < 0) {
          kfree(buf);
          return result;
        }
      }
      /* Whole newly-allocated blocks are already zeroed by ext4_alloc_block. */

      pos += (uint32_t)chunk;
    }
  }

  {
    uint32_t now = time_now();

    inode->i_size = new_size;
    if (now != 0) {
      inode->i_mtime = now;
      inode->i_ctime = now;
    }
  }
  result = ext4_write_inode(fs, ino, inode);
  kfree(buf);
  return result;
}

static uint16_t ext4_dir_rec_len(uint8_t name_len) {
  uint16_t len = (uint16_t)(8 + name_len);

  len = (uint16_t)((len + 3) & ~3U);
  return len;
}

static int ext4_dir_lookup(struct ext4_fs *fs, struct ext4_inode *dir_inode,
                           uint32_t dir_ino, const char *name, size_t length,
                           uint32_t *out_ino, uint8_t *out_type) {
  uint8_t *buf;
  uint32_t offset = 0;
  uint32_t block = 0;

  if ((dir_inode->i_mode & 0xF000U) != EXT4_S_IFDIR)
    return -ENOTDIR;

  buf = kmalloc(fs->block_size);
  if (buf == NULL)
    return -ENOMEM;

  while (offset < dir_inode->i_size) {
    uint32_t block_off = offset % fs->block_size;
    uint32_t lblock = offset / fs->block_size;
    uint16_t rec_len;
    uint32_t inode;
    uint8_t name_len;
    uint8_t file_type;
    int result;

    if (block_off == 0) {
      result = ext4_get_block(fs, dir_inode, dir_ino, lblock, false, &block);
      if (result < 0) {
        kfree(buf);
        return result;
      }
      if (block == 0) {
        offset += fs->block_size;
        continue;
      }
      result = ext4_read_block(fs, block, buf);
      if (result < 0) {
        kfree(buf);
        return result;
      }
    }

    inode = ext4_get_u32(buf, block_off / 4);
    rec_len = rd_le16(buf + block_off + 4);
    name_len = buf[block_off + 6];
    file_type = buf[block_off + 7];

    if (rec_len < 8 || block_off + rec_len > fs->block_size) {
      kfree(buf);
      return -EIO;
    }

    if (inode != 0 && name_len == length &&
        memcmp(buf + block_off + 8, name, length) == 0) {
      *out_ino = inode;
      *out_type = file_type;
      kfree(buf);
      return 0;
    }

    offset += rec_len;
  }

  kfree(buf);
  return -ENOENT;
}

static struct ext4_node *ext4_node_of(struct vfs_node *node);

static int ext4_dir_check_supported(const struct ext4_inode *inode) {
  if ((inode->i_flags & 0x00001000U) != 0) {
    printk("ext4: indexed/htree directories are not supported\n");
    return -ENOSYS;
  }
  return 0;
}
static int ext4_readdir_op(struct vfs_node *dir, size_t index, char *name,
                           size_t name_size, enum vfs_type *type) {
  struct ext4_node *dn = ext4_node_of(dir);
  struct ext4_inode dir_inode;
  uint8_t *buf;
  uint32_t offset = 0;
  uint32_t block = 0;
  size_t seen = 0;
  int result;

  if (dn == NULL || name == NULL || type == NULL || name_size == 0)
    return -EINVAL;

  result = ext4_read_inode(dn->fs, dn->ino, &dir_inode);
  if (result < 0)
    return result;
  if ((dir_inode.i_mode & 0xF000U) != EXT4_S_IFDIR)
    return -ENOTDIR;
  result = ext4_dir_check_supported(&dir_inode);
  if (result < 0)
    return result;

  buf = kmalloc(dn->fs->block_size);
  if (buf == NULL)
    return -ENOMEM;

  while (offset < dir_inode.i_size) {
    uint32_t block_off = offset % dn->fs->block_size;
    uint32_t lblock = offset / dn->fs->block_size;
    uint16_t rec_len;
    uint32_t ino;
    uint8_t name_len;
    uint8_t file_type;

    if (block_off == 0) {
      result =
          ext4_get_block(dn->fs, &dir_inode, dn->ino, lblock, false, &block);
      if (result < 0) {
        kfree(buf);
        return result;
      }
      if (block == 0) {
        offset += dn->fs->block_size;
        continue;
      }
      result = ext4_read_block(dn->fs, block, buf);
      if (result < 0) {
        kfree(buf);
        return result;
      }
    }

    ino = ext4_get_u32(buf, block_off / 4);
    rec_len = rd_le16(buf + block_off + 4);
    name_len = buf[block_off + 6];
    file_type = buf[block_off + 7];

    if (rec_len < 8 || block_off + rec_len > dn->fs->block_size) {
      kfree(buf);
      return -EIO;
    }

    if (ino != 0 && name_len != 0) {
      if (seen == index) {
        size_t copy = name_len;

        if (copy >= name_size)
          copy = name_size - 1;
        memcpy(name, buf + block_off + 8, copy);
        name[copy] = '\0';

        if (file_type == EXT4_FT_DIR)
          *type = VFS_DIR;
        else if (file_type == EXT4_FT_SYMLINK)
          *type = VFS_SYMLINK;
        else
          *type = VFS_FILE;

        kfree(buf);
        return 0;
      }
      seen++;
    }

    offset += rec_len;
  }

  kfree(buf);
  return -ENOENT;
}

static int ext4_dir_add(struct ext4_fs *fs, struct ext4_inode *dir_inode,
                        uint32_t dir_ino, const char *name, uint8_t name_len,
                        uint32_t ino, uint8_t file_type) {
  uint8_t *buf;
  uint32_t offset = 0;
  uint32_t block = 0;
  uint16_t need = ext4_dir_rec_len(name_len);
  int result;

  buf = kmalloc(fs->block_size);
  if (buf == NULL)
    return -ENOMEM;

  while (offset < dir_inode->i_size) {
    uint32_t block_off = offset % fs->block_size;
    uint32_t lblock = offset / fs->block_size;

    if (block_off == 0) {
      result = ext4_get_block(fs, dir_inode, dir_ino, lblock, false, &block);
      if (result < 0) {
        kfree(buf);
        return result;
      }
      if (block == 0) {
        offset += fs->block_size;
        continue;
      }
      result = ext4_read_block(fs, block, buf);
      if (result < 0) {
        kfree(buf);
        return result;
      }
    }

    {
      uint32_t entry_ino = ext4_get_u32(buf, block_off / 4);
      uint16_t rec_len = rd_le16(buf + block_off + 4);
      uint8_t entry_name_len = buf[block_off + 6];
      uint16_t actual = ext4_dir_rec_len(entry_name_len);

      if (rec_len < 8 || block_off + rec_len > fs->block_size) {
        kfree(buf);
        return -EIO;
      }

      if (entry_ino != 0 && entry_name_len == name_len &&
          memcmp(buf + block_off + 8, name, name_len) == 0) {
        kfree(buf);
        return -EEXIST;
      }

      if (entry_ino == 0 && rec_len >= need) {
        memset(buf + block_off, 0, rec_len);
        wr_le32(buf + block_off, ino);
        wr_le16(buf + block_off + 4, rec_len);
        buf[block_off + 6] = name_len;
        buf[block_off + 7] = file_type;
        memcpy(buf + block_off + 8, name, name_len);
        result = ext4_write_block(fs, block, buf);
        kfree(buf);
        return result;
      }

      if (entry_ino != 0 && rec_len >= (uint16_t)(actual + need)) {
        uint16_t new_rec = (uint16_t)(rec_len - actual);

        wr_le16(buf + block_off + 4, actual);
        memset(buf + block_off + actual, 0, new_rec);
        wr_le32(buf + block_off + actual, ino);
        wr_le16(buf + block_off + actual + 4, new_rec);
        buf[block_off + actual + 6] = name_len;
        buf[block_off + actual + 7] = file_type;
        memcpy(buf + block_off + actual + 8, name, name_len);
        result = ext4_write_block(fs, block, buf);
        kfree(buf);
        return result;
      }
    }

    offset += rd_le16(buf + block_off + 4);
  }

  /* Need a new block. */
  {
    uint32_t lblock = dir_inode->i_size / fs->block_size;
    uint32_t block = 0;

    result = ext4_get_block(fs, dir_inode, dir_ino, lblock, true, &block);
    if (result < 0) {
      kfree(buf);
      return result;
    }
    memset(buf, 0, fs->block_size);
    wr_le32(buf + 0, ino);
    wr_le16(buf + 4, (uint16_t)fs->block_size);
    buf[6] = name_len;
    buf[7] = file_type;
    memcpy(buf + 8, name, name_len);
    result = ext4_write_block(fs, block, buf);
    if (result < 0) {
      kfree(buf);
      return result;
    }
    dir_inode->i_size += fs->block_size;
    result = ext4_write_inode(fs, dir_ino, dir_inode);
    kfree(buf);
    return result;
  }
}

static int ext4_dir_remove(struct ext4_fs *fs, struct ext4_inode *dir_inode,
                           uint32_t dir_ino, const char *name, size_t length,
                           uint32_t *out_ino, uint8_t *out_type) {
  uint8_t *buf;
  uint32_t offset = 0;

  buf = kmalloc(fs->block_size);
  if (buf == NULL)
    return -ENOMEM;

  while (offset < dir_inode->i_size) {
    uint32_t block = 0;
    uint32_t lblock = offset / fs->block_size;
    uint32_t block_off = 0;
    uint32_t prev_off = UINT32_MAX;
    int result;

    result = ext4_get_block(fs, dir_inode, dir_ino, lblock, false, &block);
    if (result < 0) {
      kfree(buf);
      return result;
    }
    if (block == 0) {
      offset += fs->block_size;
      continue;
    }
    result = ext4_read_block(fs, block, buf);
    if (result < 0) {
      kfree(buf);
      return result;
    }

    while (block_off < fs->block_size) {
      uint32_t entry_ino = ext4_get_u32(buf, block_off / 4);
      uint16_t rec_len = rd_le16(buf + block_off + 4);
      uint8_t name_len = buf[block_off + 6];
      uint8_t file_type = buf[block_off + 7];

      if (rec_len < 8 || block_off + rec_len > fs->block_size) {
        kfree(buf);
        return -EIO;
      }

      if (entry_ino != 0 && name_len == length &&
          memcmp(buf + block_off + 8, name, length) == 0) {
        *out_ino = entry_ino;
        *out_type = file_type;
        if (prev_off != UINT32_MAX) {
          uint16_t prev_rec = rd_le16(buf + prev_off + 4);

          wr_le16(buf + prev_off + 4, (uint16_t)(prev_rec + rec_len));
          memset(buf + block_off, 0, rec_len);
          wr_le16(buf + block_off + 4, 0);
        } else {
          wr_le32(buf + block_off, 0);
          buf[block_off + 6] = 0;
          buf[block_off + 7] = 0;
          /* Keep rec_len so the block remains parseable. */
        }
        result = ext4_write_block(fs, block, buf);
        kfree(buf);
        return result;
      }

      prev_off = block_off;
      block_off += rec_len;
    }

    offset += fs->block_size;
  }

  kfree(buf);
  return -ENOENT;
}

static struct ext4_node *ext4_cache_find(struct ext4_fs *fs, uint32_t ino) {
  struct ext4_node *node;

  for (node = node_cache; node != NULL; node = node->next) {
    if (node->fs == fs && node->ino == ino)
      return node;
  }

  return NULL;
}

static void ext4_cache_remove(struct ext4_fs *fs, uint32_t ino) {
  struct ext4_node **link = &node_cache;

  while (*link != NULL) {
    struct ext4_node *node = *link;

    if (node->fs == fs && node->ino == ino) {
      *link = node->next;
      kfree(node);
      return;
    }
    link = &node->next;
  }
}

static enum vfs_type ext4_type_from_mode(uint16_t mode) {
  uint16_t fmt = mode & 0xF000U;

  if (fmt == EXT4_S_IFDIR)
    return VFS_DIR;
  if (fmt == EXT4_S_IFLNK)
    return VFS_SYMLINK;
  return VFS_FILE;
}

static struct vfs_node *ext4_make_vnode(struct ext4_fs *fs, uint32_t ino,
                                        const char *name, size_t name_len,
                                        const struct ext4_inode *inode) {
  struct ext4_node *cached;
  struct ext4_node *enode;
  struct vfs_node *node;
  enum vfs_type type;

  cached = ext4_cache_find(fs, ino);
  if (cached != NULL && cached->vnode != NULL) {
    node = cached->vnode;
    node->size = inode->i_size;
    node->mode = inode->i_mode & 07777;
    node->uid = inode->i_uid;
    node->gid = inode->i_gid;
    node->type = ext4_type_from_mode(inode->i_mode);
    return node;
  }

  type = ext4_type_from_mode(inode->i_mode);
  node = vfs_alloc_node(type, &ext4_ops, NULL);
  if (node == NULL)
    return NULL;

  enode = kmalloc(sizeof(*enode));
  if (enode == NULL) {
    kfree(node);
    return NULL;
  }
  memset(enode, 0, sizeof(*enode));
  enode->fs = fs;
  enode->ino = ino;
  enode->vnode = node;
  enode->next = node_cache;
  node_cache = enode;

  if (name_len >= VFS_NAME_SIZE)
    name_len = VFS_NAME_SIZE - 1;
  memcpy(node->name, name, name_len);
  node->name[name_len] = '\0';
  node->size = inode->i_size;
  node->mode = inode->i_mode & 07777;
  node->uid = inode->i_uid;
  node->gid = inode->i_gid;
  node->private_data = enode;
  return node;
}

static struct ext4_node *ext4_node_of(struct vfs_node *node) {
  if (node == NULL)
    return NULL;
  return (struct ext4_node *)node->private_data;
}

static struct vfs_node *ext4_lookup(struct vfs_node *dir, const char *name,
                                    size_t length) {
  struct ext4_node *dn = ext4_node_of(dir);
  struct ext4_inode dir_inode;
  struct ext4_inode inode;
  uint32_t ino = 0;
  uint8_t file_type = 0;
  struct vfs_node *node;
  int result;

  if (dn == NULL)
    return NULL;
  result = ext4_read_inode(dn->fs, dn->ino, &dir_inode);
  if (result < 0)
    return NULL;
  result = ext4_dir_lookup(dn->fs, &dir_inode, dn->ino, name, length, &ino,
                           &file_type);
  if (result < 0)
    return NULL;
  result = ext4_read_inode(dn->fs, ino, &inode);
  if (result < 0)
    return NULL;

  node = ext4_make_vnode(dn->fs, ino, name, length, &inode);
  if (node != NULL)
    node->parent = dir;
  return node;
}

struct ext4_load_context {
  struct ext4_node *en;
  struct ext4_inode *inode;
};

static int ext4_cache_load(void *context, const void *owner, uint64_t index,
                           void *page) {
  struct ext4_load_context *load = context;
  int result;

  (void)owner;
  result = ext4_inode_read(load->en->fs, load->inode, load->en->ino, page,
                           ATTO_PAGE_SIZE, index * ATTO_PAGE_SIZE);
  return result < 0 ? result : 0;
}

static int ext4_cache_read(struct vfs_node *node, struct ext4_node *en,
                           struct ext4_inode *inode, void *buffer, size_t size,
                           size_t offset) {
  struct page_cache *cache = page_cache_kernel();
  size_t done = 0;

  if (cache == NULL)
    return ext4_inode_read(en->fs, inode, en->ino, buffer, size, offset);
  if (offset >= inode->i_size)
    return 0;
  if (size > inode->i_size - offset)
    size = inode->i_size - offset;

  while (done < size) {
    size_t file_offset = offset + done;
    uint64_t page_index = file_offset / ATTO_PAGE_SIZE;
    size_t in_page = file_offset % ATTO_PAGE_SIZE;
    size_t chunk = ATTO_PAGE_SIZE - in_page;
    struct page_cache_page *page;
    const uint8_t *data;
    struct ext4_load_context load = {.en = en, .inode = inode};

    if (chunk > size - done)
      chunk = size - done;
    if (file_offset >= inode->i_size)
      break;

    {
      int error = 0;

      page = page_cache_get_page(cache, node, page_index, ext4_cache_load,
                                 &load, &error);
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
                         ((uint64_t)inode->i_size + ATTO_PAGE_SIZE - 1) /
                             ATTO_PAGE_SIZE,
                         &en->ra, ext4_cache_load, &load);
  }
  return (int)done;
}

static int ext4_symlink_op(struct vfs_node *dir, const char *name,
                           const char *target) {
  struct ext4_node *dn = ext4_node_of(dir);
  struct ext4_fs *fs;
  struct ext4_inode dir_inode;
  struct ext4_inode inode;
  uint32_t ino = 0;
  size_t name_len;
  size_t target_len;
  int result;

  if (dn == NULL || target == NULL)
    return -EINVAL;
  fs = dn->fs;
  name_len = strlen(name);
  target_len = strlen(target);
  if (name_len == 0 || name_len > 255)
    return -EINVAL;
  if (target_len == 0 || target_len >= 128)
    return -EINVAL;

  result = ext4_read_inode(fs, dn->ino, &dir_inode);
  if (result < 0)
    return result;
  if ((dir_inode.i_mode & 0xF000U) != EXT4_S_IFDIR)
    return -ENOTDIR;
  result = ext4_dir_check_supported(&dir_inode);
  if (result < 0)
    return result;

  {
    uint32_t existing = 0;
    uint8_t existing_type = 0;
    int lookup_result = ext4_dir_lookup(fs, &dir_inode, dn->ino, name, name_len,
                                        &existing, &existing_type);

    if (lookup_result == 0)
      return -EEXIST;
    if (lookup_result != -ENOENT)
      return lookup_result;
  }

  result = ext4_alloc_inode(fs, false, &ino);
  if (result < 0)
    return result;

  memset(&inode, 0, sizeof(inode));
  {
    uint32_t now = time_now();

    if (now != 0) {
      inode.i_atime = now;
      inode.i_ctime = now;
      inode.i_mtime = now;
    }
  }
  inode.i_mode = (uint16_t)(EXT4_S_IFLNK | 0777);
  inode.i_links_count = 1;
  inode.i_size = (uint32_t)target_len;

  if (target_len <= sizeof(inode.i_block)) {
    /* fast symlink: no EXTENTS_FL */
    memcpy(inode.i_block, target, target_len);
  } else {
    inode.i_flags = EXT4_EXTENTS_FL;
    {
      struct ext4_extent_header eh;
      memset(&eh, 0, sizeof(eh));
      eh.eh_magic = 0xF30A;
      eh.eh_max = (sizeof(inode.i_block) - 12) / 12;
      eh.eh_depth = 0;
      eh.eh_entries = 0;
      ext4_ext_hdr_write((uint8_t *)inode.i_block, &eh);
    }
    uint32_t lblock = 0;
    size_t written = 0;

    while (written < target_len) {
      uint32_t pblock = 0;
      uint8_t *buf;
      size_t chunk = fs->block_size;

      result = ext4_get_block(fs, &inode, ino, lblock, true, &pblock);
      if (result < 0)
        return result;
      buf = kmalloc(fs->block_size);
      if (buf == NULL)
        return -ENOMEM;
      memset(buf, 0, fs->block_size);
      if (chunk > target_len - written)
        chunk = target_len - written;
      memcpy(buf, (const uint8_t *)target + written, chunk);
      result = ext4_write_block(fs, pblock, buf);
      kfree(buf);
      if (result < 0)
        return result;
      written += chunk;
      lblock++;
    }
  }

  result = ext4_write_inode(fs, ino, &inode);
  if (result < 0)
    return result;

  result = ext4_dir_add(fs, &dir_inode, dn->ino, name, (uint8_t)name_len, ino,
                        EXT4_FT_SYMLINK);
  if (result < 0)
    return result;

  dir->size = dir_inode.i_size;
  {
    uint32_t now = time_now();

    if (now != 0) {
      dir_inode.i_mtime = now;
      dir_inode.i_ctime = now;
      (void)ext4_write_inode(fs, dn->ino, &dir_inode);
    }
  }
  return 0;
}

static int ext4_readlink_op(struct vfs_node *node, char *buffer, size_t size) {
  struct ext4_node *en = ext4_node_of(node);
  struct ext4_inode inode;
  size_t length;
  int result;

  if (en == NULL || buffer == NULL || size == 0)
    return -EINVAL;
  result = ext4_read_inode(en->fs, en->ino, &inode);
  if (result < 0)
    return result;
  if ((inode.i_mode & 0xF000U) != EXT4_S_IFLNK)
    return -EINVAL;

  length = inode.i_size;
  if (length > size)
    length = size;

  if (inode.i_size <= sizeof(inode.i_block) && inode.i_blocks == 0) {
    memcpy(buffer, inode.i_block, length);
    return (int)length;
  }

  result = ext4_inode_read(en->fs, &inode, en->ino, buffer, length, 0);
  if (result < 0)
    return result;
  return result;
}

static int ext4_read_op(struct vfs_node *node, void *buffer, size_t size,
                        size_t offset) {
  struct ext4_node *en = ext4_node_of(node);
  struct ext4_inode inode;
  int result;

  if (en == NULL)
    return -EINVAL;
  result = ext4_read_inode(en->fs, en->ino, &inode);
  if (result < 0)
    return result;
  result = ext4_cache_read(node, en, &inode, buffer, size, offset);
  if (result >= 0) {
    uint32_t now = time_now();

    node->size = inode.i_size;
    if (now != 0) {
      inode.i_atime = now;
      (void)ext4_write_inode(en->fs, en->ino, &inode);
    }
  }
  return result;
}

static int ext4_ensure_blocks(struct ext4_fs *fs, struct ext4_inode *inode,
                              uint32_t ino, size_t size, size_t offset) {
  size_t done = 0;

  while (done < size) {
    uint32_t lblock = (uint32_t)((offset + done) / fs->block_size);
    size_t within = (size_t)((offset + done) % fs->block_size);
    size_t chunk = fs->block_size - within;
    uint32_t pblock = 0;
    int result;

    if (chunk > size - done)
      chunk = size - done;
    result = ext4_get_block(fs, inode, ino, lblock, true, &pblock);
    if (result < 0)
      return result;
    if (pblock == 0)
      return -EIO;
    done += chunk;
  }
  return 0;
}

static int ext4_write_op(struct vfs_node *node, const void *buffer, size_t size,
                         size_t offset) {
  struct ext4_node *en = ext4_node_of(node);
  struct ext4_inode inode;
  struct page_cache *cache;
  size_t done = 0;
  int result;

  if (en == NULL)
    return -EINVAL;
  result = ext4_read_inode(en->fs, en->ino, &inode);
  if (result < 0)
    return result;
  if (size == 0)
    return 0;

  cache = page_cache_kernel();
  if (cache == NULL) {
    uint32_t now = time_now();
    if (now != 0) {
      inode.i_mtime = now;
      inode.i_ctime = now;
    }
    result = ext4_inode_write(en->fs, &inode, en->ino, buffer, size, offset);
    if (result >= 0)
      node->size = inode.i_size;
    return result;
  }

  result = ext4_ensure_blocks(en->fs, &inode, en->ino, size, offset);
  if (result < 0)
    return result;

  while (done < size) {
    size_t file_offset = offset + done;
    uint64_t page_index = file_offset / ATTO_PAGE_SIZE;
    size_t in_page = file_offset % ATTO_PAGE_SIZE;
    size_t chunk = ATTO_PAGE_SIZE - in_page;
    struct page_cache_page *page;
    struct ext4_load_context load = {.en = en, .inode = &inode};
    uint8_t *data;
    int error = 0;

    if (chunk > size - done)
      chunk = size - done;

    page = page_cache_get_page(cache, node, page_index, ext4_cache_load, &load,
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

  if ((uint64_t)offset + (uint64_t)size > inode.i_size)
    inode.i_size = (uint32_t)(offset + size);
  {
    uint32_t now = time_now();
    if (now != 0) {
      inode.i_mtime = now;
      inode.i_ctime = now;
    }
  }
  result = ext4_write_inode(en->fs, en->ino, &inode);
  if (result < 0)
    return result;
  node->size = inode.i_size;
  return (int)size;
}

static int ext4_create_op(struct vfs_node *dir, const char *name,
                          enum vfs_type type, uint32_t mode,
                          struct vfs_node **result_out) {
  struct ext4_node *dn = ext4_node_of(dir);
  struct ext4_fs *fs;
  struct ext4_inode dir_inode;
  struct ext4_inode inode;
  uint32_t ino = 0;
  uint8_t ft;
  int result;
  size_t name_len;

  if (dn == NULL)
    return -EINVAL;
  if (type != VFS_DIR && type != VFS_FILE)
    return -EINVAL;
  fs = dn->fs;
  name_len = strlen(name);
  if (name_len == 0 || name_len > 255)
    return -EINVAL;
  if ((name_len == 1 && name[0] == '.') ||
      (name_len == 2 && name[0] == '.' && name[1] == '.'))
    return -EINVAL;

  result = ext4_read_inode(fs, dn->ino, &dir_inode);
  if (result < 0)
    return result;
  if ((dir_inode.i_mode & 0xF000U) != EXT4_S_IFDIR)
    return -ENOTDIR;
  result = ext4_dir_check_supported(&dir_inode);
  if (result < 0)
    return result;

  {
    uint32_t now = time_now();

    if (now != 0) {
      dir_inode.i_mtime = now;
      dir_inode.i_ctime = now;
    }
  }

  {
    uint32_t existing = 0;
    uint8_t existing_type = 0;
    int lookup_result = ext4_dir_lookup(fs, &dir_inode, dn->ino, name, name_len,
                                        &existing, &existing_type);
    if (lookup_result == 0)
      return -EEXIST;
    if (lookup_result != -ENOENT)
      return lookup_result;
  }

  result = ext4_alloc_inode(fs, type == VFS_DIR, &ino);
  if (result < 0)
    return result;

  memset(&inode, 0, sizeof(inode));
  {
    uint32_t now = time_now();
    if (now != 0) {
      inode.i_atime = now;
      inode.i_ctime = now;
      inode.i_mtime = now;
    }
  }
  inode.i_mode = (uint16_t)(((type == VFS_DIR) ? EXT4_S_IFDIR : EXT4_S_IFREG) |
                            (mode & 07777));
  inode.i_links_count = (type == VFS_DIR) ? 2 : 1;
  inode.i_flags = EXT4_EXTENTS_FL;
  {
    struct ext4_extent_header eh;
    memset(&eh, 0, sizeof(eh));
    eh.eh_magic = 0xF30A;
    eh.eh_max = (sizeof(inode.i_block) - 12) / 12;
    eh.eh_depth = 0;
    eh.eh_entries = 0;
    ext4_ext_hdr_write((uint8_t *)inode.i_block, &eh);
  }
  result = ext4_write_inode(fs, ino, &inode);
  if (result < 0)
    return result;

  if (type == VFS_DIR) {
    uint8_t *buf = kmalloc(fs->block_size);
    uint32_t block = 0;

    if (buf == NULL)
      return -ENOMEM;
    result = ext4_get_block(fs, &inode, ino, 0, true, &block);
    if (result < 0) {
      kfree(buf);
      return result;
    }
    memset(buf, 0, fs->block_size);
    /* "." */
    wr_le32(buf + 0, ino);
    wr_le16(buf + 4, 12);
    buf[6] = 1;
    buf[7] = EXT4_FT_DIR;
    buf[8] = '.';
    /* ".." */
    wr_le32(buf + 12, dn->ino);
    wr_le16(buf + 16, (uint16_t)(fs->block_size - 12));
    buf[18] = 2;
    buf[19] = EXT4_FT_DIR;
    buf[20] = '.';
    buf[21] = '.';
    result = ext4_write_block(fs, block, buf);
    kfree(buf);
    if (result < 0)
      return result;

    inode.i_size = fs->block_size;
    result = ext4_write_inode(fs, ino, &inode);
    if (result < 0)
      return result;

    /* Parent gains a link because of "..". */
    dir_inode.i_links_count++;
    result = ext4_write_inode(fs, dn->ino, &dir_inode);
    if (result < 0)
      return result;
    dir->size = dir_inode.i_size;
    dir->mode = dir_inode.i_mode & 07777;
  }

  ft = (type == VFS_DIR) ? EXT4_FT_DIR : EXT4_FT_REG_FILE;
  result =
      ext4_dir_add(fs, &dir_inode, dn->ino, name, (uint8_t)name_len, ino, ft);
  if (result < 0)
    return result;

  /* dir_inode size may have changed */
  dir->size = dir_inode.i_size;

  {
    struct vfs_node *node = ext4_make_vnode(fs, ino, name, name_len, &inode);

    if (node == NULL)
      return -ENOMEM;
    node->parent = dir;
    if (result_out != NULL)
      *result_out = node;
  }
  return 0;
}

static bool ext4_dir_is_empty(struct ext4_fs *fs, struct ext4_inode *inode,
                              uint32_t ino) {
  uint8_t *buf;
  uint32_t block_size = fs->block_size;
  uint32_t offset = 0;

  if (block_size == 0)
    return false;

  buf = kmalloc(block_size);
  if (buf == NULL)
    return false;

  while (offset < inode->i_size) {
    uint32_t lblock = offset / block_size;
    uint32_t block = 0;
    uint32_t block_off = 0;
    int result;

    result = ext4_get_block(fs, inode, ino, lblock, false, &block);
    if (result < 0) {
      kfree(buf);
      return false;
    }
    if (block == 0) {
      offset += block_size;
      continue;
    }
    result = ext4_read_block(fs, block, buf);
    if (result < 0) {
      kfree(buf);
      return false;
    }
    while (block_off < block_size) {
      uint32_t entry_ino = ext4_get_u32(buf, block_off / 4);
      uint16_t rec_len = rd_le16(buf + block_off + 4);
      uint8_t name_len = buf[block_off + 6];
      const char *ename = (const char *)(buf + block_off + 8);

      if (rec_len < 8 || block_off + rec_len > block_size) {
        kfree(buf);
        return false;
      }
      if (entry_ino != 0) {
        bool dot = (name_len == 1 && ename[0] == '.');
        bool dotdot = (name_len == 2 && ename[0] == '.' && ename[1] == '.');

        if (!dot && !dotdot) {
          kfree(buf);
          return false;
        }
      }
      block_off += rec_len;
    }
    offset += block_size;
  }

  kfree(buf);
  return true;
}

static int ext4_unlink_op(struct vfs_node *dir, const char *name) {
  struct ext4_node *dn = ext4_node_of(dir);
  struct ext4_fs *fs;
  struct ext4_inode dir_inode;
  struct ext4_inode inode;
  uint32_t target_ino = 0;
  uint8_t target_type = 0;
  size_t name_len;
  int result;
  bool is_dir;

  if (dn == NULL)
    return -EINVAL;
  fs = dn->fs;
  name_len = strlen(name);
  if (name_len == 0)
    return -EINVAL;
  if ((name_len == 1 && name[0] == '.') ||
      (name_len == 2 && name[0] == '.' && name[1] == '.'))
    return -EINVAL;

  result = ext4_read_inode(fs, dn->ino, &dir_inode);
  if (result < 0)
    return result;

  {
    uint32_t now = time_now();

    if (now != 0) {
      dir_inode.i_mtime = now;
      dir_inode.i_ctime = now;
    }
  }

  result = ext4_dir_lookup(fs, &dir_inode, dn->ino, name, name_len, &target_ino,
                           &target_type);
  if (result < 0)
    return result;

  result = ext4_read_inode(fs, target_ino, &inode);
  if (result < 0)
    return result;

  is_dir = (inode.i_mode & 0xF000U) == EXT4_S_IFDIR;
  if (is_dir) {
    if (!ext4_dir_is_empty(fs, &inode, target_ino))
      return -ENOTEMPTY;
  }

  result = ext4_dir_remove(fs, &dir_inode, dn->ino, name, name_len, &target_ino,
                           &target_type);
  if (result < 0)
    return result;

  {
    struct ext4_node *cached = ext4_cache_find(fs, target_ino);
    struct page_cache *cache = page_cache_kernel();

    if (cached != NULL && cached->vnode != NULL && cache != NULL)
      page_cache_drop_owner(cache, cached->vnode);
  }

  result = ext4_free_inode_blocks(fs, &inode, target_ino);
  if (result < 0)
    return result;

  {
    uint32_t now = time_now();

    memset(&inode, 0, sizeof(inode));
    if (now != 0) {
      inode.i_dtime = now;
      inode.i_ctime = now;
    }
  }
  result = ext4_write_inode(fs, target_ino, &inode);
  if (result < 0)
    return result;

  result = ext4_free_inode(fs, target_ino, is_dir);
  if (result < 0)
    return result;

  if (is_dir) {
    if (dir_inode.i_links_count > 0)
      dir_inode.i_links_count--;
    result = ext4_write_inode(fs, dn->ino, &dir_inode);
    if (result < 0)
      return result;
    dir->mode = dir_inode.i_mode & 07777;
  }

  {
    struct ext4_node *cached = ext4_cache_find(fs, target_ino);

    if (cached != NULL && cached->vnode != NULL) {
      struct vfs_node *vnode = cached->vnode;

      /* Detach from cache before freeing through VFS. */
      ext4_cache_remove(fs, target_ino);
      vnode->private_data = NULL;
      vfs_free_node(vnode);
    }
  }

  return 0;
}

static int ext4_rename_op(struct vfs_node *old_dir, const char *old_name,
                          struct vfs_node *new_dir, const char *new_name) {
  struct ext4_node *odn = ext4_node_of(old_dir);
  struct ext4_node *ndn = ext4_node_of(new_dir);
  struct ext4_fs *fs;
  struct ext4_inode old_dir_inode;
  struct ext4_inode new_dir_inode;
  struct ext4_inode src_inode;
  uint32_t src_ino = 0;
  uint8_t src_type = 0;
  uint32_t dst_ino = 0;
  uint8_t dst_type = 0;
  size_t old_len;
  size_t new_len;
  int result;
  bool same_dir;
  bool src_is_dir;

  if (odn == NULL || ndn == NULL)
    return -EINVAL;
  fs = odn->fs;
  if (ndn->fs != fs)
    return -EXDEV;

  old_len = strlen(old_name);
  new_len = strlen(new_name);
  if (old_len == 0 || new_len == 0 || old_len > 255 || new_len > 255)
    return -EINVAL;
  if ((old_len == 1 && old_name[0] == '.') ||
      (old_len == 2 && old_name[0] == '.' && old_name[1] == '.') ||
      (new_len == 1 && new_name[0] == '.') ||
      (new_len == 2 && new_name[0] == '.' && new_name[1] == '.'))
    return -EINVAL;

  same_dir = (odn->ino == ndn->ino);

  result = ext4_read_inode(fs, odn->ino, &old_dir_inode);
  if (result < 0)
    return result;
  if (same_dir) {
    memcpy(&new_dir_inode, &old_dir_inode, sizeof(new_dir_inode));
  } else {
    result = ext4_read_inode(fs, ndn->ino, &new_dir_inode);
    if (result < 0)
      return result;
  }

  result = ext4_dir_lookup(fs, &old_dir_inode, odn->ino, old_name, old_len,
                           &src_ino, &src_type);
  if (result < 0)
    return result;

  result = ext4_read_inode(fs, src_ino, &src_inode);
  if (result < 0)
    return result;
  src_is_dir = (src_inode.i_mode & 0xF000U) == EXT4_S_IFDIR;

  /* Refuse to rename a directory into its own subtree is not fully checked
   * here (would need path walk), but VFS prevents mount/root moves and this
   * is a minimal ext4 implementation. */

  result = ext4_dir_lookup(fs, &new_dir_inode, ndn->ino, new_name, new_len,
                           &dst_ino, &dst_type);
  if (result == 0) {
    struct ext4_inode dst_inode;

    if (dst_ino == src_ino)
      return 0;

    result = ext4_read_inode(fs, dst_ino, &dst_inode);
    if (result < 0)
      return result;

    if ((dst_inode.i_mode & 0xF000U) == EXT4_S_IFDIR) {
      if (!src_is_dir)
        return -EISDIR;
      if (!ext4_dir_is_empty(fs, &dst_inode, dst_ino))
        return -ENOTEMPTY;
    } else {
      if (src_is_dir)
        return -ENOTDIR;
    }

    /* Remove destination entry. */
    {
      uint32_t removed_ino = 0;
      uint8_t removed_type = 0;

      result = ext4_dir_remove(fs, &new_dir_inode, ndn->ino, new_name, new_len,
                               &removed_ino, &removed_type);
      if (result < 0)
        return result;
    }

    if ((dst_inode.i_mode & 0xF000U) == EXT4_S_IFDIR) {
      result = ext4_free_inode_blocks(fs, &dst_inode, dst_ino);
      if (result < 0)
        return result;
      memset(&dst_inode, 0, sizeof(dst_inode));
      {
        uint32_t now = time_now();

        if (now != 0)
          dst_inode.i_dtime = now;
      }
      result = ext4_write_inode(fs, dst_ino, &dst_inode);
      if (result < 0)
        return result;
      result = ext4_free_inode(fs, dst_ino, true);
      if (result < 0)
        return result;
      if (new_dir_inode.i_links_count > 0)
        new_dir_inode.i_links_count--;
    } else {
      if (dst_inode.i_links_count > 0)
        dst_inode.i_links_count--;
      if (dst_inode.i_links_count == 0) {
        result = ext4_free_inode_blocks(fs, &dst_inode, dst_ino);
        if (result < 0)
          return result;
        {
          uint32_t now = time_now();

          dst_inode.i_dtime = now;
        }
        result = ext4_write_inode(fs, dst_ino, &dst_inode);
        if (result < 0)
          return result;
        result = ext4_free_inode(fs, dst_ino, false);
        if (result < 0)
          return result;
      } else {
        result = ext4_write_inode(fs, dst_ino, &dst_inode);
        if (result < 0)
          return result;
      }
    }

    /* If we replaced in the same dir as source, refresh old_dir_inode view. */
    if (same_dir)
      memcpy(&old_dir_inode, &new_dir_inode, sizeof(old_dir_inode));

    {
      struct ext4_node *cached = ext4_cache_find(fs, dst_ino);

      if (cached != NULL && cached->vnode != NULL) {
        struct vfs_node *vnode = cached->vnode;

        ext4_cache_remove(fs, dst_ino);
        vnode->private_data = NULL;
        vfs_free_node(vnode);
      }
    }
  } else if (result != -ENOENT) {
    return result;
  }

  /* Remove old name. */
  {
    uint32_t removed_ino = 0;
    uint8_t removed_type = 0;

    result = ext4_dir_remove(fs, &old_dir_inode, odn->ino, old_name, old_len,
                             &removed_ino, &removed_type);
    if (result < 0)
      return result;
    if (removed_ino != src_ino)
      return -EIO;
  }
  if (same_dir)
    memcpy(&new_dir_inode, &old_dir_inode, sizeof(new_dir_inode));

  /* Add new name. */
  result = ext4_dir_add(fs, &new_dir_inode, ndn->ino, new_name,
                        (uint8_t)new_len, src_ino, src_type);
  if (result < 0)
    return result;
  if (same_dir)
    memcpy(&old_dir_inode, &new_dir_inode, sizeof(old_dir_inode));

  /* Update ".." when moving a directory across parents. */
  if (src_is_dir && !same_dir) {
    uint8_t *buf = kmalloc(fs->block_size);

    if (buf == NULL)
      return -ENOMEM;
    /* ".." is the second entry in the first block for dirs we create. */
    {
      uint32_t block = 0;

      result = ext4_get_block(fs, &src_inode, src_ino, 0, false, &block);
      if (result < 0) {
        kfree(buf);
        return result;
      }
      if (block == 0) {
        kfree(buf);
        return -EIO;
      }
      result = ext4_read_block(fs, block, buf);
      if (result < 0) {
        kfree(buf);
        return result;
      }
      /* Expect "." at 0 and ".." at 12. */
      if (rd_le32(buf + 12) == 0) {
        kfree(buf);
        return -EIO;
      }
      wr_le32(buf + 12, ndn->ino);
      result = ext4_write_block(fs, block, buf);
      kfree(buf);
      if (result < 0)
        return result;
    }

    if (old_dir_inode.i_links_count > 0)
      old_dir_inode.i_links_count--;
    new_dir_inode.i_links_count++;

    result = ext4_write_inode(fs, odn->ino, &old_dir_inode);
    if (result < 0)
      return result;
    if (!same_dir) {
      result = ext4_write_inode(fs, ndn->ino, &new_dir_inode);
      if (result < 0)
        return result;
    }
  } else {
    result = ext4_write_inode(fs, odn->ino, &old_dir_inode);
    if (result < 0)
      return result;
    if (!same_dir) {
      result = ext4_write_inode(fs, ndn->ino, &new_dir_inode);
      if (result < 0)
        return result;
    }
  }

  {
    uint32_t now = time_now();

    if (now != 0) {
      src_inode.i_ctime = now;
      (void)ext4_write_inode(fs, src_ino, &src_inode);
    }
  }

  /* Update cached vnode. */
  {
    struct ext4_node *cached = ext4_cache_find(fs, src_ino);

    if (cached != NULL && cached->vnode != NULL) {
      struct vfs_node *vnode = cached->vnode;
      size_t nlen = new_len;

      if (nlen >= sizeof(vnode->name))
        nlen = sizeof(vnode->name) - 1;
      memset(vnode->name, 0, sizeof(vnode->name));
      memcpy(vnode->name, new_name, nlen);
      vnode->parent = new_dir;
    }
  }

  old_dir->size = old_dir_inode.i_size;
  old_dir->mode = old_dir_inode.i_mode & 07777;
  new_dir->size = new_dir_inode.i_size;
  new_dir->mode = new_dir_inode.i_mode & 07777;
  return 0;
}

static int ext4_truncate_op(struct vfs_node *node, uint64_t size) {
  struct ext4_node *en = ext4_node_of(node);
  struct ext4_inode inode;
  struct page_cache *cache;
  int result;

  if (en == NULL)
    return -EINVAL;
  if (node->type == VFS_DIR)
    return -EISDIR;
  if (size > UINT32_MAX)
    return -ENOSPC;

  (void)page_cache_kernel_sync_owner(node);
  result = ext4_read_inode(en->fs, en->ino, &inode);
  if (result < 0)
    return result;
  if ((inode.i_mode & 0xF000U) == EXT4_S_IFDIR)
    return -EISDIR;

  result = ext4_truncate_inode(en->fs, &inode, en->ino, (uint32_t)size);
  if (result == 0) {
    node->size = inode.i_size;
    cache = page_cache_kernel();
    if (cache != NULL) {
      uint64_t first = (uint64_t)size / ATTO_PAGE_SIZE;
      page_cache_drop_owner_from(cache, node, first);
    }
  }
  return result;
}

static bool ext4_stat_op(struct vfs_node *node, struct atto_stat *result) {
  struct ext4_node *en = ext4_node_of(node);
  struct ext4_inode inode;
  int r;

  if (en == NULL)
    return false;
  r = ext4_read_inode(en->fs, en->ino, &inode);
  if (r < 0)
    return false;

  node->size = inode.i_size;
  node->mode = inode.i_mode & 07777;
  node->uid = inode.i_uid;
  node->gid = inode.i_gid;
  result->size = node->size;
  result->mode = node->mode;
  result->uid = node->uid;
  result->gid = node->gid;
  {
    uint16_t fmt = inode.i_mode & 0xF000U;

    if (fmt == EXT4_S_IFDIR)
      result->type = ATTO_STAT_DIR;
    else if (fmt == EXT4_S_IFLNK)
      result->type = ATTO_STAT_SYMLINK;
    else
      result->type = ATTO_STAT_FILE;
  }
  result->pad = 0;
  result->ino = en->ino;
  result->dev = (uint64_t)(uintptr_t)en->fs;
  return true;
}

static int ext4_writepage_op(struct vfs_node *node, uint64_t page_index,
                             const void *data, size_t size) {
  struct ext4_node *en = ext4_node_of(node);
  struct ext4_inode inode;
  size_t offset;
  uint64_t file_size;
  int result;

  if (en == NULL || data == NULL)
    return -EINVAL;
  result = ext4_read_inode(en->fs, en->ino, &inode);
  if (result < 0)
    return result;
  file_size = inode.i_size;
  offset = (size_t)(page_index * ATTO_PAGE_SIZE);
  if ((uint64_t)offset >= file_size)
    return 0;
  if ((uint64_t)offset + size > file_size)
    size = (size_t)(file_size - (uint64_t)offset);
  if (size == 0)
    return 0;
  result = ext4_inode_write(en->fs, &inode, en->ino, data, size, offset);
  if (result < 0)
    return result;
  return (int)size;
}

static void ext4_destroy_op(struct vfs_node *node) {
  struct ext4_node *en = ext4_node_of(node);

  if (en == NULL)
    return;
  {
    struct page_cache *cache = page_cache_kernel();

    if (cache != NULL) {
      (void)page_cache_kernel_sync_owner(node);
      page_cache_drop_owner(cache, node);
    }
  }
  /* Remove from cache if still present. */
  ext4_cache_remove(en->fs, en->ino);
  node->private_data = NULL;
}

static int ext4_sync_op(struct vfs_node *node) {
  struct ext4_node *en = ext4_node_of(node);
  int result;

  if (en == NULL)
    return -EINVAL;

  result = page_cache_kernel_sync_owner(node) ? 0 : -EIO;
  if (result < 0)
    return result;
  result = ext4_write_groups(en->fs);
  if (result < 0)
    return result;
  return ext4_write_super(en->fs);
}

static const struct vfs_ops ext4_ops = {
    .fs_type = "ext4",
    .lookup = ext4_lookup,
    .read = ext4_read_op,
    .write = ext4_write_op,
    .create = ext4_create_op,
    .unlink = ext4_unlink_op,
    .rename = ext4_rename_op,
    .truncate = ext4_truncate_op,
    .stat = ext4_stat_op,
    .sync = ext4_sync_op,
    .destroy = ext4_destroy_op,
    .readdir = ext4_readdir_op,
    .symlink = ext4_symlink_op,
    .readlink = ext4_readlink_op,
    .writepage = ext4_writepage_op,
};

static int ext4_load_super(struct ext4_fs *fs) {
  uint8_t raw[1024];
  int result;

  result = ext4_read_bytes(fs, EXT4_SUPER_OFFSET, raw, sizeof(raw));
  if (result < 0)
    return result;
  memcpy(fs->sb_raw, raw, sizeof(raw));

  fs->sb.s_inodes_count = rd_le32(raw + 0);
  fs->sb.s_blocks_count = rd_le32(raw + 4);
  fs->sb.s_r_blocks_count = rd_le32(raw + 8);
  fs->sb.s_free_blocks_count = rd_le32(raw + 12);
  fs->sb.s_free_inodes_count = rd_le32(raw + 16);
  fs->sb.s_first_data_block = rd_le32(raw + 20);
  fs->sb.s_log_block_size = rd_le32(raw + 24);
  fs->sb.s_log_frag_size = rd_le32(raw + 28);
  fs->sb.s_blocks_per_group = rd_le32(raw + 32);
  fs->sb.s_frags_per_group = rd_le32(raw + 36);
  fs->sb.s_inodes_per_group = rd_le32(raw + 40);
  fs->sb.s_mtime = rd_le32(raw + 44);
  fs->sb.s_wtime = rd_le32(raw + 48);
  fs->sb.s_mnt_count = rd_le16(raw + 52);
  fs->sb.s_max_mnt_count = rd_le16(raw + 54);
  fs->sb.s_magic = rd_le16(raw + 56);
  fs->sb.s_state = rd_le16(raw + 58);
  fs->sb.s_errors = rd_le16(raw + 60);
  fs->sb.s_minor_rev_level = rd_le16(raw + 62);
  fs->sb.s_lastcheck = rd_le32(raw + 64);
  fs->sb.s_checkinterval = rd_le32(raw + 68);
  fs->sb.s_creator_os = rd_le32(raw + 72);
  fs->sb.s_rev_level = rd_le32(raw + 76);
  fs->sb.s_def_resuid = rd_le16(raw + 80);
  fs->sb.s_def_resgid = rd_le16(raw + 82);
  fs->sb.s_first_ino = rd_le32(raw + 84);
  fs->sb.s_inode_size = rd_le16(raw + 88);
  fs->sb.s_block_group_nr = rd_le16(raw + 90);
  fs->sb.s_feature_compat = rd_le32(raw + 92);
  fs->sb.s_feature_incompat = rd_le32(raw + 96);
  fs->sb.s_feature_ro_compat = rd_le32(raw + 100);
  memcpy(fs->sb.s_uuid, raw + 104, 16);
  memcpy(fs->sb.s_volume_name, raw + 120, 16);
  memcpy(fs->sb.s_last_mounted, raw + 136, 64);
  fs->sb.s_algo_bitmap = rd_le32(raw + 200);
  memcpy(fs->sb.s_journal_uuid, raw + 208, 16);
  fs->sb.s_journal_inum = rd_le32(raw + 224);
  fs->sb.s_desc_size = rd_le16(raw + 254);
  fs->sb.s_min_extra_isize = rd_le16(raw + 348);
  fs->sb.s_want_extra_isize = rd_le16(raw + 350);
  fs->sb.s_blocks_count_hi = rd_le32(raw + 336);
  fs->sb.s_free_blocks_count_hi = rd_le32(raw + 344);

  if (fs->sb.s_magic != EXT4_SUPER_MAGIC)
    return -EINVAL;
  if (fs->sb.s_log_block_size > 6)
    return -EINVAL;
  fs->block_size = 1024U << fs->sb.s_log_block_size;
  if (fs->block_size < 1024 || fs->block_size > 65536)
    return -EINVAL;
  if (fs->sb.s_blocks_per_group == 0 || fs->sb.s_inodes_per_group == 0)
    return -EINVAL;

  fs->inode_size = fs->sb.s_inode_size ? fs->sb.s_inode_size : 128;
  if (fs->sb.s_rev_level == 0)
    fs->inode_size = 128;
  if (fs->inode_size < 128 || fs->inode_size > fs->block_size)
    return -EINVAL;

  fs->desc_size = fs->sb.s_desc_size ? fs->sb.s_desc_size : 32;
  if (fs->desc_size < 32 || fs->desc_size > 64 || (fs->desc_size & 3U) != 0)
    return -EINVAL;

  {
    uint32_t compat = fs->sb.s_feature_compat;
    uint32_t incompat = fs->sb.s_feature_incompat;
    uint32_t ro = fs->sb.s_feature_ro_compat;
    /* Strict allowlist: only features implemented/tested. */
    uint32_t allowed_compat = EXT4_FEATURE_COMPAT_HAS_JOURNAL |
                              0x0008U /*EXT_ATTR*/ | 0x0010U /*RESIZE_INODE*/;
    uint32_t allowed_incompat =
        EXT4_FEATURE_INCOMPAT_FILETYPE | EXT4_FEATURE_INCOMPAT_RECOVER |
        EXT4_FEATURE_INCOMPAT_EXTENTS | EXT4_FEATURE_INCOMPAT_FLEX_BG;
    /* 64BIT is supported for desc parsing, but keep only when explicitly needed
     * by image layout; allow it. */
    allowed_incompat |= EXT4_FEATURE_INCOMPAT_64BIT;
    uint32_t allowed_ro = EXT4_FEATURE_RO_COMPAT_SPARSE_SUPER |
                          EXT4_FEATURE_RO_COMPAT_LARGE_FILE |
                          EXT4_FEATURE_RO_COMPAT_EXTRA_ISIZE;

    if ((compat & ~allowed_compat) != 0) {
      printk("ext4: unsupported compat features 0x%lx (dir_index/htree not "
             "supported)\n",
             (unsigned long)compat);
      return -ENOSYS;
    }
    if ((incompat & ~allowed_incompat) != 0) {
      printk("ext4: unsupported incompat features 0x%lx\n",
             (unsigned long)incompat);
      return -ENOSYS;
    }
    if ((ro & EXT4_FEATURE_RO_COMPAT_METADATA_CSUM) != 0) {
      printk("ext4: unsupported ro_compat METADATA_CSUM (needs checksum "
             "maintenance)\n");
      return -ENOSYS;
    }
    if ((ro & ~allowed_ro) != 0) {
      printk("ext4: unsupported ro_compat features 0x%lx\n", (unsigned long)ro);
      return -ENOSYS;
    }
  }

  fs->inodes_per_group = fs->sb.s_inodes_per_group;
  fs->blocks_per_group = fs->sb.s_blocks_per_group;
  fs->first_data_block = fs->sb.s_first_data_block;
  fs->inodes_count = fs->sb.s_inodes_count;
  fs->blocks_count =
      ((uint64_t)fs->sb.s_blocks_count_hi << 32) | fs->sb.s_blocks_count;
  if (fs->blocks_count <= fs->sb.s_first_data_block)
    return -EINVAL;
  {
    uint64_t group_count = (fs->blocks_count - fs->sb.s_first_data_block +
                            fs->sb.s_blocks_per_group - 1) /
                           fs->sb.s_blocks_per_group;
    if (group_count == 0 || group_count > 65536)
      return -EINVAL;
    fs->group_count = (uint32_t)group_count;
  }
  return 0;
}

static uint64_t ext4_group_desc_block(const struct ext4_fs *fs, uint32_t g,
                                      uint64_t lo32, uint32_t hi32) {
  (void)fs;
  (void)g;
  uint64_t v = lo32;
  if (fs->desc_size >= 64)
    v |= ((uint64_t)hi32 << 32);
  return v;
}
static uint64_t ext4_bg_block_bitmap(const struct ext4_fs *fs, uint32_t g) {
  return ext4_group_desc_block(fs, g, fs->groups[g].bg_block_bitmap,
                               fs->groups[g].bg_block_bitmap_hi);
}
static uint64_t ext4_bg_inode_bitmap(const struct ext4_fs *fs, uint32_t g) {
  return ext4_group_desc_block(fs, g, fs->groups[g].bg_inode_bitmap,
                               fs->groups[g].bg_inode_bitmap_hi);
}
static uint64_t ext4_bg_inode_table(const struct ext4_fs *fs, uint32_t g) {
  return ext4_group_desc_block(fs, g, fs->groups[g].bg_inode_table,
                               fs->groups[g].bg_inode_table_hi);
}

static int ext4_read_block_phys(struct ext4_fs *fs, uint64_t block,
                                void *buffer) {
  uint64_t offset = block * (uint64_t)fs->block_size;
  int r = ext4_read_bytes(fs, offset, buffer, fs->block_size);
  if (r < 0)
    return r;
  if ((uint32_t)r != fs->block_size)
    return -EIO;
  return 0;
}
static __attribute__((unused)) int
ext4_write_block_phys(struct ext4_fs *fs, uint64_t block, const void *buffer) {
  uint64_t offset = block * (uint64_t)fs->block_size;
  int r = ext4_write_bytes(fs, offset, buffer, fs->block_size);
  if (r < 0)
    return r;
  if ((uint32_t)r != fs->block_size)
    return -EIO;
  return 0;
}
static uint32_t ext4_bswap32(uint32_t v) {
  return ((v & 0xff) << 24) | ((v & 0xff00) << 8) | ((v & 0xff0000) >> 8) |
         ((v & 0xff000000) >> 24);
}
static uint32_t jbd2_rd32_be(const void *p) {
  return ext4_bswap32(rd_le32(p));
}
static __attribute__((unused)) void jbd2_wr32_be(void *p, uint32_t v) {
  wr_le32(p, ext4_bswap32(v));
}

static __attribute__((unused)) int
ext4_journal_read_block(struct ext4_fs *fs, uint32_t jblock, void *buffer) {
  uint32_t fs_block = 0;
  int r;
  if (!fs->journal.ready)
    return -EINVAL;
  if (jblock >= fs->journal.j_maxlen)
    return -EINVAL;
  r = ext4_get_block(fs, &fs->journal.j_inode, fs->journal.j_inum, jblock,
                     false, &fs_block);
  if (r < 0)
    return r;
  if (fs_block == 0)
    return -EIO;
  return ext4_read_block_phys(fs, fs_block, buffer);
}

static int ext4_journal_load(struct ext4_fs *fs) {
  struct ext4_journal *j = &fs->journal;
  uint8_t *buf;
  int r;
  uint32_t magic, bt, bs, maxl, first, seq, start;
  uint32_t b0 = 0;
  memset(j, 0, sizeof(*j));
  j->j_inum = fs->sb.s_journal_inum;
  if (j->j_inum == 0) {
    if ((fs->sb.s_feature_compat & EXT4_FEATURE_COMPAT_HAS_JOURNAL) != 0) {
      printk("ext4: has_journal but no journal inode\n");
      return -EINVAL;
    }
    return 0;
  }
  r = ext4_read_inode(fs, j->j_inum, &j->j_inode);
  if (r < 0) {
    printk("ext4: journal inode read failed\n");
    return r;
  }
  buf = kmalloc(fs->block_size);
  if (!buf)
    return -ENOMEM;
  /* map journal block 0 */
  r = ext4_get_block(fs, &j->j_inode, j->j_inum, 0, false, &b0);
  if (r < 0 || b0 == 0) {
    kfree(buf);
    printk("ext4: journal superblock map failed\n");
    return r < 0 ? r : -EIO;
  }
  r = ext4_read_block_phys(fs, b0, buf);
  if (r < 0) {
    kfree(buf);
    return r;
  }
  magic = jbd2_rd32_be(buf + 0);
  bt = jbd2_rd32_be(buf + 4);
  bs = jbd2_rd32_be(buf + 12);
  maxl = jbd2_rd32_be(buf + 16);
  first = jbd2_rd32_be(buf + 20);
  seq = jbd2_rd32_be(buf + 24);
  start = jbd2_rd32_be(buf + 28);
  if (magic != JBD2_MAGIC ||
      (bt != JBD2_SUPERBLOCK_V1 && bt != JBD2_SUPERBLOCK_V2)) {
    kfree(buf);
    printk("ext4: bad JBD2 superblock\n");
    return -EINVAL;
  }
  if (bs != fs->block_size || maxl < 16 || first < 1 || first >= maxl) {
    kfree(buf);
    printk("ext4: bad JBD2 geometry\n");
    return -EINVAL;
  }
  memcpy(j->j_uuid, buf + 48, 16);
  j->j_blocksize = bs;
  j->j_maxlen = maxl;
  j->j_first = first;
  j->j_sequence = seq;
  j->j_start = start;
  j->needs_recovery = (start != 0);
  j->ready = true;
  kfree(buf);
  printk("ext4: JBD2 ready seq=%u start=%u%s\n", (unsigned)seq, (unsigned)start,
         j->needs_recovery ? " (needs recovery)" : "");
  return 0;
}

bool ext4_mount(struct block_device *device, const char *mount_path) {
  struct ext4_fs *fs;
  struct ext4_inode root_inode;
  struct vfs_node *root;
  uint64_t gdt_offset;
  uint32_t desc_bytes;
  uint8_t *raw;
  uint32_t i;
  int result;

  if (device == NULL || mount_path == NULL)
    return false;
  fs = kmalloc(sizeof(*fs));
  if (fs == NULL)
    return false;
  memset(fs, 0, sizeof(*fs));
  fs->device = device;

  result = ext4_load_super(fs);
  if (result < 0) {
    kfree(fs);
    return false;
  }

  desc_bytes = fs->group_count * fs->desc_size;
  fs->groups = kmalloc(fs->group_count * sizeof(*fs->groups));
  if (fs->groups == NULL) {
    kfree(fs);
    return false;
  }
  memset(fs->groups, 0, fs->group_count * sizeof(*fs->groups));

  raw = kmalloc(desc_bytes);
  if (raw == NULL) {
    kfree(fs->groups);
    kfree(fs);
    return false;
  }
  gdt_offset = (uint64_t)(fs->first_data_block + 1) * fs->block_size;
  result = ext4_read_bytes(fs, gdt_offset, raw, desc_bytes);
  if (result < 0) {
    kfree(raw);
    kfree(fs->groups);
    kfree(fs);
    return false;
  }
  for (i = 0; i < fs->group_count; i++) {
    uint8_t *p = raw + (uint64_t)i * fs->desc_size;
    fs->groups[i].bg_block_bitmap = rd_le32(p + 0);
    fs->groups[i].bg_inode_bitmap = rd_le32(p + 4);
    fs->groups[i].bg_inode_table = rd_le32(p + 8);
    fs->groups[i].bg_free_blocks_count = rd_le16(p + 12);
    fs->groups[i].bg_free_inodes_count = rd_le16(p + 14);
    fs->groups[i].bg_used_dirs_count = rd_le16(p + 16);
    fs->groups[i].bg_checksum = rd_le16(p + 30);
    if (fs->desc_size >= 64) {
      fs->groups[i].bg_block_bitmap_hi = rd_le32(p + 32);
      fs->groups[i].bg_inode_bitmap_hi = rd_le32(p + 36);
      fs->groups[i].bg_inode_table_hi = rd_le32(p + 40);
      fs->groups[i].bg_free_blocks_count_hi = rd_le16(p + 44);
      fs->groups[i].bg_free_inodes_count_hi = rd_le16(p + 46);
      fs->groups[i].bg_used_dirs_count_hi = rd_le16(p + 48);
      fs->groups[i].bg_itable_unused_hi = rd_le16(p + 50);
    }
  }
  kfree(raw);

  result = ext4_journal_load(fs);
  if (result < 0) {
    printk("ext4: mount refused: journal load failed for %s\n", device->name);
    kfree(fs->groups);
    kfree(fs);
    return false;
  }
  if (fs->journal.needs_recovery) {
    printk("ext4: mount refused: journal needs recovery on %s (dirty/unclean "
           "journal)\n",
           device->name);
    kfree(fs->groups);
    kfree(fs);
    return false;
  }
  if ((fs->sb.s_feature_incompat & EXT4_FEATURE_INCOMPAT_RECOVER) != 0) {
    printk("ext4: mount refused: RECOVER feature set on %s (filesystem needs "
           "recovery)\n",
           device->name);
    kfree(fs->groups);
    kfree(fs);
    return false;
  }

  result = ext4_read_inode(fs, EXT4_ROOT_INO, &root_inode);
  if (result < 0) {
    kfree(fs->groups);
    kfree(fs);
    return false;
  }
  if ((root_inode.i_mode & 0xF000U) != EXT4_S_IFDIR) {
    kfree(fs->groups);
    kfree(fs);
    return false;
  }

  root = ext4_make_vnode(fs, EXT4_ROOT_INO, "/", 1, &root_inode);
  if (root == NULL) {
    kfree(fs->groups);
    kfree(fs);
    return false;
  }
  root->name[0] = '/';
  root->name[1] = '\0';
  root->parent = root;
  root->block = device;
  root->read_only = false;

  if (!vfs_mount(mount_path, root)) {
    struct ext4_node *en = ext4_node_of(root);
    ext4_cache_remove(fs, EXT4_ROOT_INO);
    (void)en;
    kfree(root);
    kfree(fs->groups);
    kfree(fs);
    return false;
  }

  printk("atto: ext4 mounted %s at %s\n", device->name, mount_path);
  return true;
}

/**
 * Check whether a block device starts with an ext4/3/4 superblock.
 *
 * The probe only reads the 1 KiB superblock at offset 1024; mount does the
 * full validation and rejects unknown incompatible features.
 */
static bool ext4_probe(struct block_device *device) {
  uint8_t raw[1024];
  uint32_t compat, incompat;
  if (device == NULL)
    return false;
  if (block_read_bytes(device, EXT4_SUPER_OFFSET, raw, sizeof(raw)) < 0)
    return false;
  if (rd_le16(raw + 56) != 0xEF53U)
    return false;
  compat = rd_le32(raw + 92);
  incompat = rd_le32(raw + 96);
  /* ext4 if it has extents/64bit/flex_bg/huge_file2/etc; ext3 handled
   * separately */
  if ((incompat & (EXT4_FEATURE_INCOMPAT_EXTENTS | EXT4_FEATURE_INCOMPAT_64BIT |
                   EXT4_FEATURE_INCOMPAT_FLEX_BG)) != 0)
    return true;
  /* also accept journaled fs that is not classic ext3-only? be conservative:
   * only extents/64bit/flex_bg */
  (void)compat;
  return false;
}

const struct fs_driver ext4_fs_driver = {
    .name = "ext4",
    .probe = ext4_probe,
    .mount = ext4_mount,
};
