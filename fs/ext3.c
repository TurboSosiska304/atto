/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/block.h>
#include <atto/errno.h>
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

#define EXT3_SUPER_MAGIC 0xEF53U
#define EXT3_SUPER_OFFSET 1024U
#define EXT3_ROOT_INO 2U

#define EXT3_FT_REG_FILE 1U
#define EXT3_FT_DIR 2U
#define EXT3_FT_SYMLINK 7U

#define EXT3_S_IFREG 0100000U
#define EXT3_S_IFDIR 0040000U
#define EXT3_S_IFLNK 0120000U

#define EXT3_NDIR_BLOCKS 12U
#define EXT3_IND_BLOCK 12U
#define EXT3_DIND_BLOCK 13U
#define EXT3_N_BLOCKS 15U

struct ext3_super {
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
  uint16_t s_desc_size;
  uint32_t s_journal_inum;
  uint32_t s_journal_dev;
  uint32_t s_last_orphan;
  uint8_t s_journal_uuid[16];
};

struct ext3_group_desc {
  uint32_t bg_block_bitmap;
  uint32_t bg_inode_bitmap;
  uint32_t bg_inode_table;
  uint16_t bg_free_blocks_count;
  uint16_t bg_free_inodes_count;
  uint16_t bg_used_dirs_count;
  uint16_t bg_pad;
  uint8_t bg_reserved[12];
};

struct ext3_inode {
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
  uint32_t i_block[EXT3_N_BLOCKS];
  uint32_t i_generation;
  uint32_t i_file_acl;
  uint32_t i_dir_acl;
  uint32_t i_faddr;
  uint8_t i_osd2[12];
};

struct ext3_dirent {
  uint32_t inode;
  uint16_t rec_len;
  uint8_t name_len;
  uint8_t file_type;
};

#define JBD2_MAGIC 0xc03b3998U
#define JBD2_BLOCKTYPE_DESCRIPTOR 1U
#define JBD2_BLOCKTYPE_COMMIT 2U
#define JBD2_BLOCKTYPE_SUPERBLOCK_V1 3U
#define JBD2_BLOCKTYPE_SUPERBLOCK_V2 4U
#define JBD2_BLOCKTYPE_REVOKE 5U
#define JBD2_FLAG_ESCAPE 1U
#define JBD2_FLAG_SAME_UUID 2U
#define JBD2_FLAG_DELETED 4U
#define JBD2_FLAG_LAST_TAG 8U
#define JBD2_FEATURE_COMPAT_CHECKSUM 0x00000001U
#define JBD2_FEATURE_INCOMPAT_REVOKE 0x00000001U
#define JBD2_FEATURE_INCOMPAT_64BIT 0x00000002U
#define JBD2_FEATURE_INCOMPAT_ASYNC_COMMIT 0x00000004U
#define JBD2_FEATURE_INCOMPAT_CSUM_V2 0x00000008U
#define JBD2_FEATURE_INCOMPAT_CSUM_V3 0x00000010U

struct ext3_journal {
  bool ready;
  bool needs_recovery;
  uint32_t j_inum;
  uint32_t j_blocksize;
  uint32_t j_maxlen;
  uint32_t j_first;
  uint32_t j_start;
  uint32_t j_sequence;
  uint32_t j_feature_compat;
  uint32_t j_feature_incompat;
  uint32_t j_feature_ro_compat;
  uint8_t j_uuid[16];
  struct ext3_inode j_inode;
};

struct ext3_tx {
  bool active;
  uint32_t tid;
  uint32_t nblocks;
  uint32_t max_data;
  uint32_t tags[128];
  uint64_t targets[128];
  uint16_t tag_flags[128];
  uint8_t *data[128];
  uint32_t count;
};

struct ext3_fs {
  struct block_device *device;
  uint32_t block_size;
  uint32_t inodes_per_group;
  uint32_t blocks_per_group;
  uint32_t inode_size;
  uint32_t first_data_block;
  uint32_t group_count;
  uint32_t inodes_count;
  uint32_t blocks_count;
  struct ext3_super sb;
  uint8_t sb_raw[1024];
  struct ext3_group_desc *groups;
  struct ext3_journal journal;
  struct ext3_tx tx;
};

struct ext3_node {
  struct ext3_fs *fs;
  uint32_t ino;
  struct vfs_node *vnode;
  struct ext3_node *next;
  struct page_cache_readahead ra;
};

static struct ext3_node *node_cache;
static const struct vfs_ops ext3_ops;

static int ext3_journal_load(struct ext3_fs *fs);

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

static int ext3_read_bytes(struct ext3_fs *fs, uint64_t offset, void *buffer,
                           size_t size) {
  return block_read_bytes(fs->device, offset, buffer, size);
}

static int ext3_write_bytes(struct ext3_fs *fs, uint64_t offset,
                            const void *buffer, size_t size) {
  return block_write_bytes(fs->device, offset, buffer, size);
}

static int ext3_read_block(struct ext3_fs *fs, uint32_t block, void *buffer) {
  uint64_t offset = (uint64_t)block * fs->block_size;
  int result = ext3_read_bytes(fs, offset, buffer, fs->block_size);

  if (result < 0)
    return result;
  if ((uint32_t)result != fs->block_size)
    return -EIO;
  return 0;
}

static int ext3_write_block(struct ext3_fs *fs, uint32_t block,
                            const void *buffer) {
  uint64_t offset = (uint64_t)block * fs->block_size;
  int result = ext3_write_bytes(fs, offset, buffer, fs->block_size);

  if (result < 0)
    return result;
  if ((uint32_t)result != fs->block_size)
    return -EIO;
  return 0;
}

static int ext3_write_super(struct ext3_fs *fs) {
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
  /* No orphan recovery on this simple ext3 implementation. */
  wr_le32(raw + 232, 0);

  result = ext3_write_bytes(fs, EXT3_SUPER_OFFSET, raw, 1024);
  if (result < 0)
    return result;
  return 0;
}

static int ext3_write_groups(struct ext3_fs *fs) {
  uint32_t desc_size =
      fs->group_count * (uint32_t)sizeof(struct ext3_group_desc);
  uint8_t *raw;
  uint32_t index;
  uint64_t offset;
  int result;

  raw = kmalloc(desc_size);
  if (raw == NULL)
    return -ENOMEM;
  memset(raw, 0, desc_size);

  for (index = 0; index < fs->group_count; index++) {
    uint8_t *p = raw + index * sizeof(struct ext3_group_desc);

    wr_le32(p + 0, fs->groups[index].bg_block_bitmap);
    wr_le32(p + 4, fs->groups[index].bg_inode_bitmap);
    wr_le32(p + 8, fs->groups[index].bg_inode_table);
    wr_le16(p + 12, fs->groups[index].bg_free_blocks_count);
    wr_le16(p + 14, fs->groups[index].bg_free_inodes_count);
    wr_le16(p + 16, fs->groups[index].bg_used_dirs_count);
    wr_le16(p + 18, fs->groups[index].bg_pad);
  }

  offset = (uint64_t)(fs->first_data_block + 1) * fs->block_size;
  result = ext3_write_bytes(fs, offset, raw, desc_size);
  kfree(raw);
  if (result < 0)
    return result;
  return 0;
}

static int ext3_read_inode(struct ext3_fs *fs, uint32_t ino,
                           struct ext3_inode *inode) {
  uint32_t group;
  uint32_t index;
  uint64_t offset;
  uint8_t raw[128];
  int result;

  if (ino == 0 || ino > fs->inodes_count)
    return -EINVAL;

  group = (ino - 1) / fs->inodes_per_group;
  index = (ino - 1) % fs->inodes_per_group;
  if (group >= fs->group_count)
    return -EINVAL;

  offset = (uint64_t)fs->groups[group].bg_inode_table * fs->block_size +
           (uint64_t)index * fs->inode_size;
  result = ext3_read_bytes(fs, offset, raw, sizeof(raw));
  if (result < 0)
    return result;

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
  for (uint32_t i = 0; i < EXT3_N_BLOCKS; i++)
    inode->i_block[i] = rd_le32(raw + 40 + i * 4);
  inode->i_generation = rd_le32(raw + 100);
  inode->i_file_acl = rd_le32(raw + 104);
  inode->i_dir_acl = rd_le32(raw + 108);
  inode->i_faddr = rd_le32(raw + 112);
  memcpy(inode->i_osd2, raw + 116, 12);
  return 0;
}

static int ext3_write_inode(struct ext3_fs *fs, uint32_t ino,
                            const struct ext3_inode *inode) {
  uint32_t group;
  uint32_t index;
  uint64_t offset;
  uint8_t raw[128];
  int result;

  if (ino == 0 || ino > fs->inodes_count)
    return -EINVAL;

  group = (ino - 1) / fs->inodes_per_group;
  index = (ino - 1) % fs->inodes_per_group;
  if (group >= fs->group_count)
    return -EINVAL;

  memset(raw, 0, sizeof(raw));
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
  for (uint32_t i = 0; i < EXT3_N_BLOCKS; i++)
    wr_le32(raw + 40 + i * 4, inode->i_block[i]);
  wr_le32(raw + 100, inode->i_generation);
  wr_le32(raw + 104, inode->i_file_acl);
  wr_le32(raw + 108, inode->i_dir_acl);
  wr_le32(raw + 112, inode->i_faddr);
  memcpy(raw + 116, inode->i_osd2, 12);

  offset = (uint64_t)fs->groups[group].bg_inode_table * fs->block_size +
           (uint64_t)index * fs->inode_size;
  result = ext3_write_bytes(fs, offset, raw, sizeof(raw));
  if (result < 0)
    return result;
  return 0;
}

static int ext3_alloc_block(struct ext3_fs *fs, uint32_t *out_block) {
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

    result = ext3_read_block(fs, fs->groups[group].bg_block_bitmap, bitmap);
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
      result = ext3_write_block(fs, fs->groups[group].bg_block_bitmap, bitmap);
      if (result < 0) {
        kfree(bitmap);
        return result;
      }

      fs->groups[group].bg_free_blocks_count--;
      if (fs->sb.s_free_blocks_count > 0)
        fs->sb.s_free_blocks_count--;
      result = ext3_write_groups(fs);
      if (result < 0) {
        kfree(bitmap);
        return result;
      }
      result = ext3_write_super(fs);
      if (result < 0) {
        kfree(bitmap);
        return result;
      }

      /* Zero the new block. */
      memset(bitmap, 0, fs->block_size);
      result = ext3_write_block(fs, block, bitmap);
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

static int ext3_free_block(struct ext3_fs *fs, uint32_t block) {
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

  result = ext3_read_block(fs, fs->groups[group].bg_block_bitmap, bitmap);
  if (result < 0) {
    kfree(bitmap);
    return result;
  }
  if (!ext2_bitmap_test(bitmap, index)) {
    kfree(bitmap);
    return 0;
  }

  ext2_bitmap_clear(bitmap, index);
  result = ext3_write_block(fs, fs->groups[group].bg_block_bitmap, bitmap);
  if (result < 0) {
    kfree(bitmap);
    return result;
  }
  kfree(bitmap);

  fs->groups[group].bg_free_blocks_count++;
  fs->sb.s_free_blocks_count++;
  result = ext3_write_groups(fs);
  if (result < 0)
    return result;
  return ext3_write_super(fs);
}

static int ext3_alloc_inode(struct ext3_fs *fs, bool directory,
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

    result = ext3_read_block(fs, fs->groups[group].bg_inode_bitmap, bitmap);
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
      result = ext3_write_block(fs, fs->groups[group].bg_inode_bitmap, bitmap);
      if (result < 0) {
        kfree(bitmap);
        return result;
      }

      fs->groups[group].bg_free_inodes_count--;
      if (directory)
        fs->groups[group].bg_used_dirs_count++;
      if (fs->sb.s_free_inodes_count > 0)
        fs->sb.s_free_inodes_count--;
      result = ext3_write_groups(fs);
      if (result < 0) {
        kfree(bitmap);
        return result;
      }
      result = ext3_write_super(fs);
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

static int ext3_free_inode(struct ext3_fs *fs, uint32_t ino, bool directory) {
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

  result = ext3_read_block(fs, fs->groups[group].bg_inode_bitmap, bitmap);
  if (result < 0) {
    kfree(bitmap);
    return result;
  }
  if (!ext2_bitmap_test(bitmap, index)) {
    kfree(bitmap);
    return 0;
  }

  ext2_bitmap_clear(bitmap, index);
  result = ext3_write_block(fs, fs->groups[group].bg_inode_bitmap, bitmap);
  kfree(bitmap);
  if (result < 0)
    return result;

  fs->groups[group].bg_free_inodes_count++;
  if (directory && fs->groups[group].bg_used_dirs_count > 0)
    fs->groups[group].bg_used_dirs_count--;
  fs->sb.s_free_inodes_count++;
  result = ext3_write_groups(fs);
  if (result < 0)
    return result;
  return ext3_write_super(fs);
}

static uint32_t ext3_ptrs_per_block(struct ext3_fs *fs) {
  return fs->block_size / 4;
}

static uint32_t ext3_get_u32(const uint8_t *buf, uint32_t index) {
  return rd_le32(buf + index * 4);
}

static void ext3_set_u32(uint8_t *buf, uint32_t index, uint32_t value) {
  wr_le32(buf + index * 4, value);
}

static int ext3_get_block(struct ext3_fs *fs, struct ext3_inode *inode,
                          uint32_t ino, uint32_t lblock, bool create,
                          uint32_t *out_block) {
  uint32_t ptrs = ext3_ptrs_per_block(fs);
  uint8_t *buf = NULL;
  int result;

  *out_block = 0;
  if (ptrs == 0)
    return -EIO;

  if (lblock < EXT3_NDIR_BLOCKS) {
    if (inode->i_block[lblock] != 0) {
      *out_block = inode->i_block[lblock];
      return 0;
    }
    if (!create)
      return 0;
    result = ext3_alloc_block(fs, out_block);
    if (result < 0)
      return result;
    inode->i_block[lblock] = *out_block;
    inode->i_blocks += fs->block_size / 512;
    return ext3_write_inode(fs, ino, inode);
  }

  lblock -= EXT3_NDIR_BLOCKS;
  if (lblock < ptrs) {
    uint32_t ind = inode->i_block[EXT3_IND_BLOCK];

    buf = kmalloc(fs->block_size);
    if (buf == NULL)
      return -ENOMEM;

    if (ind == 0) {
      if (!create) {
        kfree(buf);
        return 0;
      }
      result = ext3_alloc_block(fs, &ind);
      if (result < 0) {
        kfree(buf);
        return result;
      }
      inode->i_block[EXT3_IND_BLOCK] = ind;
      inode->i_blocks += fs->block_size / 512;
      result = ext3_write_inode(fs, ino, inode);
      if (result < 0) {
        kfree(buf);
        return result;
      }
    }

    result = ext3_read_block(fs, ind, buf);
    if (result < 0) {
      kfree(buf);
      return result;
    }

    *out_block = ext3_get_u32(buf, lblock);
    if (*out_block == 0) {
      if (!create) {
        kfree(buf);
        return 0;
      }
      result = ext3_alloc_block(fs, out_block);
      if (result < 0) {
        kfree(buf);
        return result;
      }
      ext3_set_u32(buf, lblock, *out_block);
      result = ext3_write_block(fs, ind, buf);
      if (result < 0) {
        kfree(buf);
        return result;
      }
      inode->i_blocks += fs->block_size / 512;
      result = ext3_write_inode(fs, ino, inode);
      if (result < 0) {
        kfree(buf);
        return result;
      }
    }
    kfree(buf);
    return 0;
  }

  lblock -= ptrs;
  if (lblock < ptrs * ptrs) {
    uint32_t dind = inode->i_block[EXT3_DIND_BLOCK];
    uint32_t ind_index = lblock / ptrs;
    uint32_t entry_index = lblock % ptrs;
    uint32_t ind_block;

    buf = kmalloc(fs->block_size);
    if (buf == NULL)
      return -ENOMEM;

    if (dind == 0) {
      if (!create) {
        kfree(buf);
        return 0;
      }
      result = ext3_alloc_block(fs, &dind);
      if (result < 0) {
        kfree(buf);
        return result;
      }
      inode->i_block[EXT3_DIND_BLOCK] = dind;
      inode->i_blocks += fs->block_size / 512;
      result = ext3_write_inode(fs, ino, inode);
      if (result < 0) {
        kfree(buf);
        return result;
      }
    }

    result = ext3_read_block(fs, dind, buf);
    if (result < 0) {
      kfree(buf);
      return result;
    }
    ind_block = ext3_get_u32(buf, ind_index);
    if (ind_block == 0) {
      if (!create) {
        kfree(buf);
        return 0;
      }
      result = ext3_alloc_block(fs, &ind_block);
      if (result < 0) {
        kfree(buf);
        return result;
      }
      ext3_set_u32(buf, ind_index, ind_block);
      result = ext3_write_block(fs, dind, buf);
      if (result < 0) {
        kfree(buf);
        return result;
      }
      inode->i_blocks += fs->block_size / 512;
      result = ext3_write_inode(fs, ino, inode);
      if (result < 0) {
        kfree(buf);
        return result;
      }
    }

    result = ext3_read_block(fs, ind_block, buf);
    if (result < 0) {
      kfree(buf);
      return result;
    }
    *out_block = ext3_get_u32(buf, entry_index);
    if (*out_block == 0) {
      if (!create) {
        kfree(buf);
        return 0;
      }
      result = ext3_alloc_block(fs, out_block);
      if (result < 0) {
        kfree(buf);
        return result;
      }
      ext3_set_u32(buf, entry_index, *out_block);
      result = ext3_write_block(fs, ind_block, buf);
      if (result < 0) {
        kfree(buf);
        return result;
      }
      inode->i_blocks += fs->block_size / 512;
      result = ext3_write_inode(fs, ino, inode);
      if (result < 0) {
        kfree(buf);
        return result;
      }
    }

    kfree(buf);
    return 0;
  }

  return -ENOSPC;
}

static int ext3_free_inode_blocks(struct ext3_fs *fs, struct ext3_inode *inode,
                                  uint32_t ino) {
  uint32_t ptrs = ext3_ptrs_per_block(fs);
  uint8_t *buf = NULL;
  uint32_t i;
  int result;

  if (ptrs == 0)
    return -EIO;

  for (i = 0; i < EXT3_NDIR_BLOCKS; i++) {
    if (inode->i_block[i] != 0) {
      result = ext3_free_block(fs, inode->i_block[i]);
      if (result < 0)
        return result;
      inode->i_block[i] = 0;
    }
  }

  if (inode->i_block[EXT3_IND_BLOCK] != 0) {
    buf = kmalloc(fs->block_size);
    if (buf == NULL)
      return -ENOMEM;
    result = ext3_read_block(fs, inode->i_block[EXT3_IND_BLOCK], buf);
    if (result < 0) {
      kfree(buf);
      return result;
    }
    for (i = 0; i < ptrs; i++) {
      uint32_t block = ext3_get_u32(buf, i);

      if (block != 0) {
        result = ext3_free_block(fs, block);
        if (result < 0) {
          kfree(buf);
          return result;
        }
      }
    }
    kfree(buf);
    result = ext3_free_block(fs, inode->i_block[EXT3_IND_BLOCK]);
    if (result < 0)
      return result;
    inode->i_block[EXT3_IND_BLOCK] = 0;
  }

  if (inode->i_block[EXT3_DIND_BLOCK] != 0) {
    uint32_t j;

    buf = kmalloc(fs->block_size);
    if (buf == NULL)
      return -ENOMEM;
    result = ext3_read_block(fs, inode->i_block[EXT3_DIND_BLOCK], buf);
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
        uint32_t ind_block = ext3_get_u32(l1, i);

        if (ind_block == 0)
          continue;
        result = ext3_read_block(fs, ind_block, buf);
        if (result < 0) {
          kfree(l1);
          kfree(buf);
          return result;
        }
        for (j = 0; j < ptrs; j++) {
          uint32_t block = ext3_get_u32(buf, j);

          if (block != 0) {
            result = ext3_free_block(fs, block);
            if (result < 0) {
              kfree(l1);
              kfree(buf);
              return result;
            }
          }
        }
        result = ext3_free_block(fs, ind_block);
        if (result < 0) {
          kfree(l1);
          kfree(buf);
          return result;
        }
      }
      kfree(l1);
    }
    kfree(buf);
    result = ext3_free_block(fs, inode->i_block[EXT3_DIND_BLOCK]);
    if (result < 0)
      return result;
    inode->i_block[EXT3_DIND_BLOCK] = 0;
  }

  inode->i_blocks = 0;
  inode->i_size = 0;
  return ext3_write_inode(fs, ino, inode);
}

static int ext3_inode_read(struct ext3_fs *fs, struct ext3_inode *inode,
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

    result = ext3_get_block(fs, inode, ino, lblock, false, &pblock);
    if (result < 0) {
      kfree(block_buf);
      return result;
    }

    if (pblock == 0) {
      memset(out + done, 0, chunk);
    } else {
      result = ext3_read_block(fs, pblock, block_buf);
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

static int ext3_inode_write(struct ext3_fs *fs, struct ext3_inode *inode,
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

    result = ext3_get_block(fs, inode, ino, lblock, true, &pblock);
    if (result < 0) {
      kfree(block_buf);
      return result;
    }
    if (pblock == 0) {
      kfree(block_buf);
      return -EIO;
    }

    if (within != 0 || chunk != fs->block_size) {
      result = ext3_read_block(fs, pblock, block_buf);
      if (result < 0) {
        kfree(block_buf);
        return result;
      }
    }
    memcpy(block_buf + within, in + done, chunk);
    result = ext3_write_block(fs, pblock, block_buf);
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
  return ext3_write_inode(fs, ino, inode) < 0 ? -EIO : (int)done;
}

static int ext3_truncate_inode(struct ext3_fs *fs, struct ext3_inode *inode,
                               uint32_t ino, uint32_t new_size) {
  uint32_t old_size = inode->i_size;
  uint8_t *buf = NULL;
  int result;

  if (new_size == old_size) {
    uint32_t now = time_now();

    if (now != 0) {
      inode->i_mtime = now;
      inode->i_ctime = now;
      (void)ext3_write_inode(fs, ino, inode);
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
    uint32_t ptrs = ext3_ptrs_per_block(fs);

    if (ptrs == 0)
      return -EIO;

    /* Zero tail of the last kept block. */
    if ((new_size % fs->block_size) != 0) {
      uint32_t pblock = 0;
      uint32_t keep_lblock = new_size / fs->block_size;
      size_t within = new_size % fs->block_size;

      result = ext3_get_block(fs, inode, ino, keep_lblock, false, &pblock);
      if (result < 0) {
        kfree(buf);
        return result;
      }
      if (pblock != 0) {
        result = ext3_read_block(fs, pblock, buf);
        if (result < 0) {
          kfree(buf);
          return result;
        }
        memset(buf + within, 0, fs->block_size - within);
        result = ext3_write_block(fs, pblock, buf);
        if (result < 0) {
          kfree(buf);
          return result;
        }
      }
    }

    first_free = (new_size + fs->block_size - 1) / fs->block_size;
    old_last = (old_size + fs->block_size - 1) / fs->block_size;

    for (lblock = first_free; lblock < old_last; lblock++) {
      uint32_t pblock = 0;

      result = ext3_get_block(fs, inode, ino, lblock, false, &pblock);
      if (result < 0) {
        kfree(buf);
        return result;
      }
      if (pblock == 0)
        continue;

      result = ext3_free_block(fs, pblock);
      if (result < 0) {
        kfree(buf);
        return result;
      }

      /* Clear pointer. */
      if (lblock < EXT3_NDIR_BLOCKS) {
        inode->i_block[lblock] = 0;
      } else {
        uint32_t idx = lblock - EXT3_NDIR_BLOCKS;

        if (idx < ptrs) {
          uint32_t ind = inode->i_block[EXT3_IND_BLOCK];

          if (ind != 0) {
            result = ext3_read_block(fs, ind, buf);
            if (result < 0) {
              kfree(buf);
              return result;
            }
            ext3_set_u32(buf, idx, 0);
            result = ext3_write_block(fs, ind, buf);
            if (result < 0) {
              kfree(buf);
              return result;
            }
          }
        } else {
          uint32_t dind = inode->i_block[EXT3_DIND_BLOCK];
          uint32_t idx2 = idx - ptrs;
          uint32_t ind_index = idx2 / ptrs;
          uint32_t entry_index = idx2 % ptrs;

          if (dind != 0) {
            uint32_t ind_block = 0;

            result = ext3_read_block(fs, dind, buf);
            if (result < 0) {
              kfree(buf);
              return result;
            }
            ind_block = ext3_get_u32(buf, ind_index);
            if (ind_block != 0) {
              result = ext3_read_block(fs, ind_block, buf);
              if (result < 0) {
                kfree(buf);
                return result;
              }
              ext3_set_u32(buf, entry_index, 0);
              result = ext3_write_block(fs, ind_block, buf);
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
    if (inode->i_block[EXT3_IND_BLOCK] != 0) {
      bool empty = true;
      uint32_t i;

      result = ext3_read_block(fs, inode->i_block[EXT3_IND_BLOCK], buf);
      if (result < 0) {
        kfree(buf);
        return result;
      }
      for (i = 0; i < ptrs; i++) {
        if (ext3_get_u32(buf, i) != 0) {
          empty = false;
          break;
        }
      }
      if (empty) {
        result = ext3_free_block(fs, inode->i_block[EXT3_IND_BLOCK]);
        if (result < 0) {
          kfree(buf);
          return result;
        }
        inode->i_block[EXT3_IND_BLOCK] = 0;
        if (inode->i_blocks >= fs->block_size / 512)
          inode->i_blocks -= fs->block_size / 512;
      }
    }

    if (inode->i_block[EXT3_DIND_BLOCK] != 0) {
      bool dind_empty = true;
      uint32_t i;
      uint8_t *l1 = kmalloc(fs->block_size);

      if (l1 == NULL) {
        kfree(buf);
        return -ENOMEM;
      }
      result = ext3_read_block(fs, inode->i_block[EXT3_DIND_BLOCK], l1);
      if (result < 0) {
        kfree(l1);
        kfree(buf);
        return result;
      }
      for (i = 0; i < ptrs; i++) {
        uint32_t ind_block = ext3_get_u32(l1, i);
        bool ind_empty = true;
        uint32_t j;

        if (ind_block == 0)
          continue;
        result = ext3_read_block(fs, ind_block, buf);
        if (result < 0) {
          kfree(l1);
          kfree(buf);
          return result;
        }
        for (j = 0; j < ptrs; j++) {
          if (ext3_get_u32(buf, j) != 0) {
            ind_empty = false;
            break;
          }
        }
        if (ind_empty) {
          result = ext3_free_block(fs, ind_block);
          if (result < 0) {
            kfree(l1);
            kfree(buf);
            return result;
          }
          ext3_set_u32(l1, i, 0);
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
          if (ext3_get_u32(l1, i) != 0) {
            dind_empty = false;
            break;
          }
        }
      }
      if (dind_empty) {
        result = ext3_write_block(fs, inode->i_block[EXT3_DIND_BLOCK], l1);
        (void)result;
        result = ext3_free_block(fs, inode->i_block[EXT3_DIND_BLOCK]);
        if (result < 0) {
          kfree(l1);
          kfree(buf);
          return result;
        }
        inode->i_block[EXT3_DIND_BLOCK] = 0;
        if (inode->i_blocks >= fs->block_size / 512)
          inode->i_blocks -= fs->block_size / 512;
      } else {
        result = ext3_write_block(fs, inode->i_block[EXT3_DIND_BLOCK], l1);
        if (result < 0) {
          kfree(l1);
          kfree(buf);
          return result;
        }
      }
      kfree(l1);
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

      result = ext3_get_block(fs, inode, ino, lblock, true, &pblock);
      if (result < 0) {
        kfree(buf);
        return result;
      }
      if (pblock == 0) {
        kfree(buf);
        return -EIO;
      }
      result = ext3_read_block(fs, pblock, buf);
      if (result < 0) {
        kfree(buf);
        return result;
      }
      memset(buf + within, 0, chunk);
      result = ext3_write_block(fs, pblock, buf);
      if (result < 0) {
        kfree(buf);
        return result;
      }
      pos = old_size + (uint32_t)chunk;
    }

    /* Ensure remaining new blocks exist (allocated zeroed by ext3_alloc_block).
     */
    while (pos < new_size) {
      uint32_t lblock = pos / fs->block_size;
      uint32_t pblock = 0;
      size_t within = pos % fs->block_size;
      size_t chunk = fs->block_size - within;

      if (pos + chunk > new_size)
        chunk = (size_t)(new_size - pos);

      result = ext3_get_block(fs, inode, ino, lblock, true, &pblock);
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
        result = ext3_read_block(fs, pblock, buf);
        if (result < 0) {
          kfree(buf);
          return result;
        }
        memset(buf + within, 0, chunk);
        result = ext3_write_block(fs, pblock, buf);
        if (result < 0) {
          kfree(buf);
          return result;
        }
      }
      /* Whole newly-allocated blocks are already zeroed by ext3_alloc_block. */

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
  result = ext3_write_inode(fs, ino, inode);
  kfree(buf);
  return result;
}

static uint16_t ext3_dir_rec_len(uint8_t name_len) {
  uint16_t len = (uint16_t)(8 + name_len);

  len = (uint16_t)((len + 3) & ~3U);
  return len;
}

static int ext3_dir_lookup(struct ext3_fs *fs, struct ext3_inode *dir_inode,
                           uint32_t dir_ino, const char *name, size_t length,
                           uint32_t *out_ino, uint8_t *out_type) {
  uint8_t *buf;
  uint32_t offset = 0;
  uint32_t block = 0;

  if ((dir_inode->i_mode & 0xF000U) != EXT3_S_IFDIR)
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
      result = ext3_get_block(fs, dir_inode, dir_ino, lblock, false, &block);
      if (result < 0) {
        kfree(buf);
        return result;
      }
      if (block == 0) {
        offset += fs->block_size;
        continue;
      }
      result = ext3_read_block(fs, block, buf);
      if (result < 0) {
        kfree(buf);
        return result;
      }
    }

    inode = ext3_get_u32(buf, block_off / 4);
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

static struct ext3_node *ext3_node_of(struct vfs_node *node);

static int ext3_dir_check_supported(const struct ext3_inode *inode) {
  if ((inode->i_flags & 0x00001000U) != 0) {
    printk("ext3: indexed/htree directories are not supported\n");
    return -ENOSYS;
  }
  return 0;
}
static int ext3_readdir_op(struct vfs_node *dir, size_t index, char *name,
                           size_t name_size, enum vfs_type *type) {
  struct ext3_node *dn = ext3_node_of(dir);
  struct ext3_inode dir_inode;
  uint8_t *buf;
  uint32_t offset = 0;
  uint32_t block = 0;
  size_t seen = 0;
  int result;

  if (dn == NULL || name == NULL || type == NULL || name_size == 0)
    return -EINVAL;

  result = ext3_read_inode(dn->fs, dn->ino, &dir_inode);
  if (result < 0)
    return result;
  if ((dir_inode.i_mode & 0xF000U) != EXT3_S_IFDIR)
    return -ENOTDIR;
  result = ext3_dir_check_supported(&dir_inode);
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
          ext3_get_block(dn->fs, &dir_inode, dn->ino, lblock, false, &block);
      if (result < 0) {
        kfree(buf);
        return result;
      }
      if (block == 0) {
        offset += dn->fs->block_size;
        continue;
      }
      result = ext3_read_block(dn->fs, block, buf);
      if (result < 0) {
        kfree(buf);
        return result;
      }
    }

    ino = ext3_get_u32(buf, block_off / 4);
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

        if (file_type == EXT3_FT_DIR)
          *type = VFS_DIR;
        else if (file_type == EXT3_FT_SYMLINK)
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

static int ext3_dir_add(struct ext3_fs *fs, struct ext3_inode *dir_inode,
                        uint32_t dir_ino, const char *name, uint8_t name_len,
                        uint32_t ino, uint8_t file_type) {
  uint8_t *buf;
  uint32_t offset = 0;
  uint32_t block = 0;
  uint16_t need = ext3_dir_rec_len(name_len);
  int result;

  buf = kmalloc(fs->block_size);
  if (buf == NULL)
    return -ENOMEM;

  while (offset < dir_inode->i_size) {
    uint32_t block_off = offset % fs->block_size;
    uint32_t lblock = offset / fs->block_size;

    if (block_off == 0) {
      result = ext3_get_block(fs, dir_inode, dir_ino, lblock, false, &block);
      if (result < 0) {
        kfree(buf);
        return result;
      }
      if (block == 0) {
        offset += fs->block_size;
        continue;
      }
      result = ext3_read_block(fs, block, buf);
      if (result < 0) {
        kfree(buf);
        return result;
      }
    }

    {
      uint32_t entry_ino = ext3_get_u32(buf, block_off / 4);
      uint16_t rec_len = rd_le16(buf + block_off + 4);
      uint8_t entry_name_len = buf[block_off + 6];
      uint16_t actual = ext3_dir_rec_len(entry_name_len);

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
        result = ext3_write_block(fs, block, buf);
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
        result = ext3_write_block(fs, block, buf);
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

    result = ext3_get_block(fs, dir_inode, dir_ino, lblock, true, &block);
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
    result = ext3_write_block(fs, block, buf);
    if (result < 0) {
      kfree(buf);
      return result;
    }
    dir_inode->i_size += fs->block_size;
    result = ext3_write_inode(fs, dir_ino, dir_inode);
    kfree(buf);
    return result;
  }
}

static int ext3_dir_remove(struct ext3_fs *fs, struct ext3_inode *dir_inode,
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

    result = ext3_get_block(fs, dir_inode, dir_ino, lblock, false, &block);
    if (result < 0) {
      kfree(buf);
      return result;
    }
    if (block == 0) {
      offset += fs->block_size;
      continue;
    }
    result = ext3_read_block(fs, block, buf);
    if (result < 0) {
      kfree(buf);
      return result;
    }

    while (block_off < fs->block_size) {
      uint32_t entry_ino = ext3_get_u32(buf, block_off / 4);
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
        result = ext3_write_block(fs, block, buf);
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

static struct ext3_node *ext3_cache_find(struct ext3_fs *fs, uint32_t ino) {
  struct ext3_node *node;

  for (node = node_cache; node != NULL; node = node->next) {
    if (node->fs == fs && node->ino == ino)
      return node;
  }

  return NULL;
}

static void ext3_cache_remove(struct ext3_fs *fs, uint32_t ino) {
  struct ext3_node **link = &node_cache;

  while (*link != NULL) {
    struct ext3_node *node = *link;

    if (node->fs == fs && node->ino == ino) {
      *link = node->next;
      kfree(node);
      return;
    }
    link = &node->next;
  }
}

static enum vfs_type ext3_type_from_mode(uint16_t mode) {
  uint16_t fmt = mode & 0xF000U;

  if (fmt == EXT3_S_IFDIR)
    return VFS_DIR;
  if (fmt == EXT3_S_IFLNK)
    return VFS_SYMLINK;
  return VFS_FILE;
}

static struct vfs_node *ext3_make_vnode(struct ext3_fs *fs, uint32_t ino,
                                        const char *name, size_t name_len,
                                        const struct ext3_inode *inode) {
  struct ext3_node *cached;
  struct ext3_node *enode;
  struct vfs_node *node;
  enum vfs_type type;

  cached = ext3_cache_find(fs, ino);
  if (cached != NULL && cached->vnode != NULL) {
    node = cached->vnode;
    node->size = inode->i_size;
    node->mode = inode->i_mode & 07777;
    node->uid = inode->i_uid;
    node->gid = inode->i_gid;
    node->type = ext3_type_from_mode(inode->i_mode);
    return node;
  }

  type = ext3_type_from_mode(inode->i_mode);
  node = vfs_alloc_node(type, &ext3_ops, NULL);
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

static struct ext3_node *ext3_node_of(struct vfs_node *node) {
  if (node == NULL)
    return NULL;
  return (struct ext3_node *)node->private_data;
}

static struct vfs_node *ext3_lookup(struct vfs_node *dir, const char *name,
                                    size_t length) {
  struct ext3_node *dn = ext3_node_of(dir);
  struct ext3_inode dir_inode;
  struct ext3_inode inode;
  uint32_t ino = 0;
  uint8_t file_type = 0;
  struct vfs_node *node;
  int result;

  if (dn == NULL)
    return NULL;
  result = ext3_read_inode(dn->fs, dn->ino, &dir_inode);
  if (result < 0)
    return NULL;
  result = ext3_dir_lookup(dn->fs, &dir_inode, dn->ino, name, length, &ino,
                           &file_type);
  if (result < 0)
    return NULL;
  result = ext3_read_inode(dn->fs, ino, &inode);
  if (result < 0)
    return NULL;

  node = ext3_make_vnode(dn->fs, ino, name, length, &inode);
  if (node != NULL)
    node->parent = dir;
  return node;
}

struct ext3_load_context {
  struct ext3_node *en;
  struct ext3_inode *inode;
};

static int ext3_cache_load(void *context, const void *owner, uint64_t index,
                           void *page) {
  struct ext3_load_context *load = context;
  int result;

  (void)owner;
  result = ext3_inode_read(load->en->fs, load->inode, load->en->ino, page,
                           ATTO_PAGE_SIZE, index * ATTO_PAGE_SIZE);
  return result < 0 ? result : 0;
}

static int ext3_cache_read(struct vfs_node *node, struct ext3_node *en,
                           struct ext3_inode *inode, void *buffer, size_t size,
                           size_t offset) {
  struct page_cache *cache = page_cache_kernel();
  size_t done = 0;

  if (cache == NULL)
    return ext3_inode_read(en->fs, inode, en->ino, buffer, size, offset);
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
    struct ext3_load_context load = {.en = en, .inode = inode};

    if (chunk > size - done)
      chunk = size - done;
    if (file_offset >= inode->i_size)
      break;

    {
      int error = 0;

      page = page_cache_get_page(cache, node, page_index, ext3_cache_load,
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
                         &en->ra, ext3_cache_load, &load);
  }
  return (int)done;
}

static int ext3_symlink_op(struct vfs_node *dir, const char *name,
                           const char *target) {
  struct ext3_node *dn = ext3_node_of(dir);
  struct ext3_fs *fs;
  struct ext3_inode dir_inode;
  struct ext3_inode inode;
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

  result = ext3_read_inode(fs, dn->ino, &dir_inode);
  if (result < 0)
    return result;
  if ((dir_inode.i_mode & 0xF000U) != EXT3_S_IFDIR)
    return -ENOTDIR;
  result = ext3_dir_check_supported(&dir_inode);
  if (result < 0)
    return result;

  {
    uint32_t existing = 0;
    uint8_t existing_type = 0;
    int lookup_result = ext3_dir_lookup(fs, &dir_inode, dn->ino, name, name_len,
                                        &existing, &existing_type);

    if (lookup_result == 0)
      return -EEXIST;
    if (lookup_result != -ENOENT)
      return lookup_result;
  }

  result = ext3_alloc_inode(fs, false, &ino);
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
  inode.i_mode = (uint16_t)(EXT3_S_IFLNK | 0777);
  inode.i_links_count = 1;
  inode.i_size = (uint32_t)target_len;

  if (target_len <= sizeof(inode.i_block)) {
    memcpy(inode.i_block, target, target_len);
  } else {
    uint32_t lblock = 0;
    size_t written = 0;

    while (written < target_len) {
      uint32_t pblock = 0;
      uint8_t *buf;
      size_t chunk = fs->block_size;

      result = ext3_get_block(fs, &inode, ino, lblock, true, &pblock);
      if (result < 0)
        return result;
      buf = kmalloc(fs->block_size);
      if (buf == NULL)
        return -ENOMEM;
      memset(buf, 0, fs->block_size);
      if (chunk > target_len - written)
        chunk = target_len - written;
      memcpy(buf, (const uint8_t *)target + written, chunk);
      result = ext3_write_block(fs, pblock, buf);
      kfree(buf);
      if (result < 0)
        return result;
      written += chunk;
      lblock++;
    }
    inode.i_blocks = (lblock * fs->block_size + 511) / 512;
  }

  result = ext3_write_inode(fs, ino, &inode);
  if (result < 0)
    return result;

  result = ext3_dir_add(fs, &dir_inode, dn->ino, name, (uint8_t)name_len, ino,
                        EXT3_FT_SYMLINK);
  if (result < 0)
    return result;

  dir->size = dir_inode.i_size;
  {
    uint32_t now = time_now();

    if (now != 0) {
      dir_inode.i_mtime = now;
      dir_inode.i_ctime = now;
      (void)ext3_write_inode(fs, dn->ino, &dir_inode);
    }
  }
  return 0;
}

static int ext3_readlink_op(struct vfs_node *node, char *buffer, size_t size) {
  struct ext3_node *en = ext3_node_of(node);
  struct ext3_inode inode;
  size_t length;
  int result;

  if (en == NULL || buffer == NULL || size == 0)
    return -EINVAL;
  result = ext3_read_inode(en->fs, en->ino, &inode);
  if (result < 0)
    return result;
  if ((inode.i_mode & 0xF000U) != EXT3_S_IFLNK)
    return -EINVAL;

  length = inode.i_size;
  if (length > size)
    length = size;

  if (inode.i_size <= sizeof(inode.i_block) && inode.i_blocks == 0) {
    memcpy(buffer, inode.i_block, length);
    return (int)length;
  }

  result = ext3_inode_read(en->fs, &inode, en->ino, buffer, length, 0);
  if (result < 0)
    return result;
  return result;
}

static int ext3_read_op(struct vfs_node *node, void *buffer, size_t size,
                        size_t offset) {
  struct ext3_node *en = ext3_node_of(node);
  struct ext3_inode inode;
  int result;

  if (en == NULL)
    return -EINVAL;
  result = ext3_read_inode(en->fs, en->ino, &inode);
  if (result < 0)
    return result;
  result = ext3_cache_read(node, en, &inode, buffer, size, offset);
  if (result >= 0) {
    uint32_t now = time_now();

    node->size = inode.i_size;
    if (now != 0) {
      inode.i_atime = now;
      (void)ext3_write_inode(en->fs, en->ino, &inode);
    }
  }
  return result;
}

static int ext3_ensure_blocks(struct ext3_fs *fs, struct ext3_inode *inode,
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
    result = ext3_get_block(fs, inode, ino, lblock, true, &pblock);
    if (result < 0)
      return result;
    if (pblock == 0)
      return -EIO;
    done += chunk;
  }
  return 0;
}

static int ext3_write_op(struct vfs_node *node, const void *buffer, size_t size,
                         size_t offset) {
  struct ext3_node *en = ext3_node_of(node);
  struct ext3_inode inode;
  struct page_cache *cache;
  size_t done = 0;
  int result;

  if (en == NULL)
    return -EINVAL;
  result = ext3_read_inode(en->fs, en->ino, &inode);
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
    result = ext3_inode_write(en->fs, &inode, en->ino, buffer, size, offset);
    if (result >= 0)
      node->size = inode.i_size;
    return result;
  }

  result = ext3_ensure_blocks(en->fs, &inode, en->ino, size, offset);
  if (result < 0)
    return result;

  while (done < size) {
    size_t file_offset = offset + done;
    uint64_t page_index = file_offset / ATTO_PAGE_SIZE;
    size_t in_page = file_offset % ATTO_PAGE_SIZE;
    size_t chunk = ATTO_PAGE_SIZE - in_page;
    struct page_cache_page *page;
    struct ext3_load_context load = {.en = en, .inode = &inode};
    uint8_t *data;
    int error = 0;

    if (chunk > size - done)
      chunk = size - done;

    page = page_cache_get_page(cache, node, page_index, ext3_cache_load, &load,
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
  result = ext3_write_inode(en->fs, en->ino, &inode);
  if (result < 0)
    return result;
  node->size = inode.i_size;
  return (int)size;
}

static int ext3_create_op(struct vfs_node *dir, const char *name,
                          enum vfs_type type, uint32_t mode,
                          struct vfs_node **result_out) {
  struct ext3_node *dn = ext3_node_of(dir);
  struct ext3_fs *fs;
  struct ext3_inode dir_inode;
  struct ext3_inode inode;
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

  result = ext3_read_inode(fs, dn->ino, &dir_inode);
  if (result < 0)
    return result;
  if ((dir_inode.i_mode & 0xF000U) != EXT3_S_IFDIR)
    return -ENOTDIR;
  result = ext3_dir_check_supported(&dir_inode);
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
    int lookup_result = ext3_dir_lookup(fs, &dir_inode, dn->ino, name, name_len,
                                        &existing, &existing_type);
    if (lookup_result == 0)
      return -EEXIST;
    if (lookup_result != -ENOENT)
      return lookup_result;
  }

  result = ext3_alloc_inode(fs, type == VFS_DIR, &ino);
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
  inode.i_mode = (uint16_t)(((type == VFS_DIR) ? EXT3_S_IFDIR : EXT3_S_IFREG) |
                            (mode & 07777));
  inode.i_links_count = (type == VFS_DIR) ? 2 : 1;
  result = ext3_write_inode(fs, ino, &inode);
  if (result < 0)
    return result;

  if (type == VFS_DIR) {
    uint8_t *buf = kmalloc(fs->block_size);
    uint32_t block = 0;

    if (buf == NULL)
      return -ENOMEM;
    result = ext3_alloc_block(fs, &block);
    if (result < 0) {
      kfree(buf);
      return result;
    }
    memset(buf, 0, fs->block_size);
    /* "." */
    wr_le32(buf + 0, ino);
    wr_le16(buf + 4, 12);
    buf[6] = 1;
    buf[7] = EXT3_FT_DIR;
    buf[8] = '.';
    /* ".." */
    wr_le32(buf + 12, dn->ino);
    wr_le16(buf + 16, (uint16_t)(fs->block_size - 12));
    buf[18] = 2;
    buf[19] = EXT3_FT_DIR;
    buf[20] = '.';
    buf[21] = '.';
    result = ext3_write_block(fs, block, buf);
    kfree(buf);
    if (result < 0)
      return result;

    inode.i_block[0] = block;
    inode.i_size = fs->block_size;
    inode.i_blocks = fs->block_size / 512;
    result = ext3_write_inode(fs, ino, &inode);
    if (result < 0)
      return result;

    /* Parent gains a link because of "..". */
    dir_inode.i_links_count++;
    result = ext3_write_inode(fs, dn->ino, &dir_inode);
    if (result < 0)
      return result;
    /* update cached parent node */
    dir->size = dir_inode.i_size;
    dir->mode = dir_inode.i_mode & 07777;
  }

  ft = (type == VFS_DIR) ? EXT3_FT_DIR : EXT3_FT_REG_FILE;
  result =
      ext3_dir_add(fs, &dir_inode, dn->ino, name, (uint8_t)name_len, ino, ft);
  if (result < 0)
    return result;

  /* dir_inode size may have changed */
  dir->size = dir_inode.i_size;

  {
    struct vfs_node *node = ext3_make_vnode(fs, ino, name, name_len, &inode);

    if (node == NULL)
      return -ENOMEM;
    node->parent = dir;
    if (result_out != NULL)
      *result_out = node;
  }
  return 0;
}

static bool ext3_dir_is_empty(struct ext3_fs *fs, struct ext3_inode *inode,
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

    result = ext3_get_block(fs, inode, ino, lblock, false, &block);
    if (result < 0) {
      kfree(buf);
      return false;
    }
    if (block == 0) {
      offset += block_size;
      continue;
    }
    result = ext3_read_block(fs, block, buf);
    if (result < 0) {
      kfree(buf);
      return false;
    }
    while (block_off < block_size) {
      uint32_t entry_ino = ext3_get_u32(buf, block_off / 4);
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

static int ext3_unlink_op(struct vfs_node *dir, const char *name) {
  struct ext3_node *dn = ext3_node_of(dir);
  struct ext3_fs *fs;
  struct ext3_inode dir_inode;
  struct ext3_inode inode;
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

  result = ext3_read_inode(fs, dn->ino, &dir_inode);
  if (result < 0)
    return result;

  {
    uint32_t now = time_now();

    if (now != 0) {
      dir_inode.i_mtime = now;
      dir_inode.i_ctime = now;
    }
  }

  result = ext3_dir_lookup(fs, &dir_inode, dn->ino, name, name_len, &target_ino,
                           &target_type);
  if (result < 0)
    return result;

  result = ext3_read_inode(fs, target_ino, &inode);
  if (result < 0)
    return result;

  is_dir = (inode.i_mode & 0xF000U) == EXT3_S_IFDIR;
  if (is_dir) {
    if (!ext3_dir_is_empty(fs, &inode, target_ino))
      return -ENOTEMPTY;
  }

  result = ext3_dir_remove(fs, &dir_inode, dn->ino, name, name_len, &target_ino,
                           &target_type);
  if (result < 0)
    return result;

  {
    struct ext3_node *cached = ext3_cache_find(fs, target_ino);
    struct page_cache *cache = page_cache_kernel();

    if (cached != NULL && cached->vnode != NULL && cache != NULL)
      page_cache_drop_owner(cache, cached->vnode);
  }

  result = ext3_free_inode_blocks(fs, &inode, target_ino);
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
  result = ext3_write_inode(fs, target_ino, &inode);
  if (result < 0)
    return result;

  result = ext3_free_inode(fs, target_ino, is_dir);
  if (result < 0)
    return result;

  if (is_dir) {
    if (dir_inode.i_links_count > 0)
      dir_inode.i_links_count--;
    result = ext3_write_inode(fs, dn->ino, &dir_inode);
    if (result < 0)
      return result;
    dir->mode = dir_inode.i_mode & 07777;
  }

  {
    struct ext3_node *cached = ext3_cache_find(fs, target_ino);

    if (cached != NULL && cached->vnode != NULL) {
      struct vfs_node *vnode = cached->vnode;

      /* Detach from cache before freeing through VFS. */
      ext3_cache_remove(fs, target_ino);
      vnode->private_data = NULL;
      vfs_free_node(vnode);
    }
  }

  return 0;
}

static int ext3_rename_op(struct vfs_node *old_dir, const char *old_name,
                          struct vfs_node *new_dir, const char *new_name) {
  struct ext3_node *odn = ext3_node_of(old_dir);
  struct ext3_node *ndn = ext3_node_of(new_dir);
  struct ext3_fs *fs;
  struct ext3_inode old_dir_inode;
  struct ext3_inode new_dir_inode;
  struct ext3_inode src_inode;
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

  result = ext3_read_inode(fs, odn->ino, &old_dir_inode);
  if (result < 0)
    return result;
  if (same_dir) {
    memcpy(&new_dir_inode, &old_dir_inode, sizeof(new_dir_inode));
  } else {
    result = ext3_read_inode(fs, ndn->ino, &new_dir_inode);
    if (result < 0)
      return result;
  }

  result = ext3_dir_lookup(fs, &old_dir_inode, odn->ino, old_name, old_len,
                           &src_ino, &src_type);
  if (result < 0)
    return result;

  result = ext3_read_inode(fs, src_ino, &src_inode);
  if (result < 0)
    return result;
  src_is_dir = (src_inode.i_mode & 0xF000U) == EXT3_S_IFDIR;

  /* Refuse to rename a directory into its own subtree is not fully checked
   * here (would need path walk), but VFS prevents mount/root moves and this
   * is a minimal ext3 implementation. */

  result = ext3_dir_lookup(fs, &new_dir_inode, ndn->ino, new_name, new_len,
                           &dst_ino, &dst_type);
  if (result == 0) {
    struct ext3_inode dst_inode;

    if (dst_ino == src_ino)
      return 0;

    result = ext3_read_inode(fs, dst_ino, &dst_inode);
    if (result < 0)
      return result;

    if ((dst_inode.i_mode & 0xF000U) == EXT3_S_IFDIR) {
      if (!src_is_dir)
        return -EISDIR;
      if (!ext3_dir_is_empty(fs, &dst_inode, dst_ino))
        return -ENOTEMPTY;
    } else {
      if (src_is_dir)
        return -ENOTDIR;
    }

    /* Remove destination entry. */
    {
      uint32_t removed_ino = 0;
      uint8_t removed_type = 0;

      result = ext3_dir_remove(fs, &new_dir_inode, ndn->ino, new_name, new_len,
                               &removed_ino, &removed_type);
      if (result < 0)
        return result;
    }

    if ((dst_inode.i_mode & 0xF000U) == EXT3_S_IFDIR) {
      result = ext3_free_inode_blocks(fs, &dst_inode, dst_ino);
      if (result < 0)
        return result;
      memset(&dst_inode, 0, sizeof(dst_inode));
      {
        uint32_t now = time_now();

        if (now != 0)
          dst_inode.i_dtime = now;
      }
      result = ext3_write_inode(fs, dst_ino, &dst_inode);
      if (result < 0)
        return result;
      result = ext3_free_inode(fs, dst_ino, true);
      if (result < 0)
        return result;
      if (new_dir_inode.i_links_count > 0)
        new_dir_inode.i_links_count--;
    } else {
      if (dst_inode.i_links_count > 0)
        dst_inode.i_links_count--;
      if (dst_inode.i_links_count == 0) {
        result = ext3_free_inode_blocks(fs, &dst_inode, dst_ino);
        if (result < 0)
          return result;
        {
          uint32_t now = time_now();

          dst_inode.i_dtime = now;
        }
        result = ext3_write_inode(fs, dst_ino, &dst_inode);
        if (result < 0)
          return result;
        result = ext3_free_inode(fs, dst_ino, false);
        if (result < 0)
          return result;
      } else {
        result = ext3_write_inode(fs, dst_ino, &dst_inode);
        if (result < 0)
          return result;
      }
    }

    /* If we replaced in the same dir as source, refresh old_dir_inode view. */
    if (same_dir)
      memcpy(&old_dir_inode, &new_dir_inode, sizeof(old_dir_inode));

    {
      struct ext3_node *cached = ext3_cache_find(fs, dst_ino);

      if (cached != NULL && cached->vnode != NULL) {
        struct vfs_node *vnode = cached->vnode;

        ext3_cache_remove(fs, dst_ino);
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

    result = ext3_dir_remove(fs, &old_dir_inode, odn->ino, old_name, old_len,
                             &removed_ino, &removed_type);
    if (result < 0)
      return result;
    if (removed_ino != src_ino)
      return -EIO;
  }
  if (same_dir)
    memcpy(&new_dir_inode, &old_dir_inode, sizeof(new_dir_inode));

  /* Add new name. */
  result = ext3_dir_add(fs, &new_dir_inode, ndn->ino, new_name,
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

      result = ext3_get_block(fs, &src_inode, src_ino, 0, false, &block);
      if (result < 0) {
        kfree(buf);
        return result;
      }
      if (block == 0) {
        kfree(buf);
        return -EIO;
      }
      result = ext3_read_block(fs, block, buf);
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
      result = ext3_write_block(fs, block, buf);
      kfree(buf);
      if (result < 0)
        return result;
    }

    if (old_dir_inode.i_links_count > 0)
      old_dir_inode.i_links_count--;
    new_dir_inode.i_links_count++;

    result = ext3_write_inode(fs, odn->ino, &old_dir_inode);
    if (result < 0)
      return result;
    if (!same_dir) {
      result = ext3_write_inode(fs, ndn->ino, &new_dir_inode);
      if (result < 0)
        return result;
    }
  } else {
    result = ext3_write_inode(fs, odn->ino, &old_dir_inode);
    if (result < 0)
      return result;
    if (!same_dir) {
      result = ext3_write_inode(fs, ndn->ino, &new_dir_inode);
      if (result < 0)
        return result;
    }
  }

  {
    uint32_t now = time_now();

    if (now != 0) {
      src_inode.i_ctime = now;
      (void)ext3_write_inode(fs, src_ino, &src_inode);
    }
  }

  /* Update cached vnode. */
  {
    struct ext3_node *cached = ext3_cache_find(fs, src_ino);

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

static int ext3_truncate_op(struct vfs_node *node, uint64_t size) {
  struct ext3_node *en = ext3_node_of(node);
  struct ext3_inode inode;
  struct page_cache *cache;
  int result;

  if (en == NULL)
    return -EINVAL;
  if (node->type == VFS_DIR)
    return -EISDIR;
  if (size > UINT32_MAX)
    return -ENOSPC;

  (void)page_cache_kernel_sync_owner(node);
  result = ext3_read_inode(en->fs, en->ino, &inode);
  if (result < 0)
    return result;
  if ((inode.i_mode & 0xF000U) == EXT3_S_IFDIR)
    return -EISDIR;

  result = ext3_truncate_inode(en->fs, &inode, en->ino, (uint32_t)size);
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

static bool ext3_stat_op(struct vfs_node *node, struct atto_stat *result) {
  struct ext3_node *en = ext3_node_of(node);
  struct ext3_inode inode;
  int r;

  if (en == NULL)
    return false;
  r = ext3_read_inode(en->fs, en->ino, &inode);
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

    if (fmt == EXT3_S_IFDIR)
      result->type = ATTO_STAT_DIR;
    else if (fmt == EXT3_S_IFLNK)
      result->type = ATTO_STAT_SYMLINK;
    else
      result->type = ATTO_STAT_FILE;
  }
  result->pad = 0;
  result->ino = en->ino;
  result->dev = (uint64_t)(uintptr_t)en->fs;
  return true;
}

static int ext3_writepage_op(struct vfs_node *node, uint64_t page_index,
                             const void *data, size_t size) {
  struct ext3_node *en = ext3_node_of(node);
  struct ext3_inode inode;
  size_t offset;
  uint64_t file_size;
  int result;

  if (en == NULL || data == NULL)
    return -EINVAL;
  result = ext3_read_inode(en->fs, en->ino, &inode);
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
  result = ext3_inode_write(en->fs, &inode, en->ino, data, size, offset);
  if (result < 0)
    return result;
  return (int)size;
}

static void ext3_destroy_op(struct vfs_node *node) {
  struct ext3_node *en = ext3_node_of(node);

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
  ext3_cache_remove(en->fs, en->ino);
  node->private_data = NULL;
}

static int ext3_sync_op(struct vfs_node *node) {
  struct ext3_node *en = ext3_node_of(node);
  int result;

  if (en == NULL)
    return -EINVAL;

  result = page_cache_kernel_sync_owner(node) ? 0 : -EIO;
  if (result < 0)
    return result;
  result = ext3_write_groups(en->fs);
  if (result < 0)
    return result;
  return ext3_write_super(en->fs);
}

static const struct vfs_ops ext3_ops = {
    .fs_type = "ext3",
    .lookup = ext3_lookup,
    .read = ext3_read_op,
    .write = ext3_write_op,
    .create = ext3_create_op,
    .unlink = ext3_unlink_op,
    .rename = ext3_rename_op,
    .truncate = ext3_truncate_op,
    .stat = ext3_stat_op,
    .sync = ext3_sync_op,
    .destroy = ext3_destroy_op,
    .readdir = ext3_readdir_op,
    .symlink = ext3_symlink_op,
    .readlink = ext3_readlink_op,
    .writepage = ext3_writepage_op,
};

static int ext3_load_super(struct ext3_fs *fs) {
  uint8_t raw[1024];
  int result;

  result = ext3_read_bytes(fs, EXT3_SUPER_OFFSET, raw, sizeof(raw));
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
  fs->sb.s_desc_size = rd_le16(raw + 254);
  if (fs->sb.s_desc_size == 0)
    fs->sb.s_desc_size = 32;
  fs->sb.s_journal_inum = rd_le32(raw + 224);
  fs->sb.s_journal_dev = rd_le32(raw + 228);
  fs->sb.s_last_orphan = rd_le32(raw + 232);
  memcpy(fs->sb.s_journal_uuid, raw + 208, 16);

  if (fs->sb.s_magic != EXT3_SUPER_MAGIC)
    return -EINVAL;

  /* Classic ext3: filetype+journal; reject extents/64bit/etc. */
  if ((fs->sb.s_feature_incompat & ~0x0006U) != 0) {
    printk("ext3: unsupported incompat features 0x%lx\n",
           (unsigned long)fs->sb.s_feature_incompat);
    return -ENOSYS;
  }
  if ((fs->sb.s_feature_compat & 0x0004U) == 0) {
    printk("ext3: missing HAS_JOURNAL (not ext3)\n");
    return -EINVAL;
  }
  /* reject dir_index/htree and other unimplemented compat features */
  if ((fs->sb.s_feature_compat & ~0x000CU) != 0) { /* HAS_JOURNAL|EXT_ATTR */
    printk("ext3: unsupported compat features 0x%lx (dir_index/htree not "
           "supported)\n",
           (unsigned long)fs->sb.s_feature_compat);
    return -ENOSYS;
  }
  if ((fs->sb.s_feature_ro_compat & ~0x0003U) !=
      0) { /* sparse_super|large_file */
    printk("ext3: unsupported ro_compat features 0x%lx\n",
           (unsigned long)fs->sb.s_feature_ro_compat);
    return -ENOSYS;
  }

  if (fs->sb.s_inodes_count == 0 ||
      fs->sb.s_blocks_count <= fs->sb.s_first_data_block)
    return -EINVAL;
  if (fs->sb.s_log_block_size > 2)
    return -EINVAL;

  fs->block_size = 1024U << fs->sb.s_log_block_size;
  if (fs->block_size != 1024 && fs->block_size != 2048 &&
      fs->block_size != 4096)
    return -EINVAL;
  if (fs->sb.s_blocks_per_group == 0 || fs->sb.s_inodes_per_group == 0)
    return -EINVAL;

  fs->inode_size = fs->sb.s_inode_size;
  if (fs->sb.s_rev_level == 0)
    fs->inode_size = 128;
  if (fs->inode_size < 128 || fs->inode_size > fs->block_size)
    return -EINVAL;

  fs->inodes_per_group = fs->sb.s_inodes_per_group;
  fs->blocks_per_group = fs->sb.s_blocks_per_group;
  fs->first_data_block = fs->sb.s_first_data_block;
  fs->inodes_count = fs->sb.s_inodes_count;
  fs->blocks_count = fs->sb.s_blocks_count;

  {
    uint64_t group_count =
        ((uint64_t)fs->sb.s_blocks_count - fs->sb.s_first_data_block +
         fs->sb.s_blocks_per_group - 1) /
        fs->sb.s_blocks_per_group;

    if (group_count == 0 || group_count > 65536)
      return -EINVAL;
    if ((uint64_t)group_count * fs->sb.s_inodes_per_group > UINT32_MAX)
      return -EINVAL;
    fs->group_count = (uint32_t)group_count;
  }
  return 0;
}

bool ext3_mount(struct block_device *device, const char *mount_path) {
  struct ext3_fs *fs;
  struct ext3_inode root_inode;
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

  result = ext3_load_super(fs);
  if (result < 0) {
    kfree(fs);
    return false;
  }

  desc_bytes = fs->group_count * (uint32_t)sizeof(struct ext3_group_desc);
  fs->groups = kmalloc(desc_bytes);
  if (fs->groups == NULL) {
    kfree(fs);
    return false;
  }
  memset(fs->groups, 0, desc_bytes);

  raw = kmalloc(desc_bytes);
  if (raw == NULL) {
    kfree(fs->groups);
    kfree(fs);
    return false;
  }

  gdt_offset = (uint64_t)(fs->first_data_block + 1) * fs->block_size;
  result = ext3_read_bytes(fs, gdt_offset, raw, desc_bytes);
  if (result < 0) {
    kfree(raw);
    kfree(fs->groups);
    kfree(fs);
    return false;
  }

  for (i = 0; i < fs->group_count; i++) {
    uint8_t *p = raw + i * 32;

    fs->groups[i].bg_block_bitmap = rd_le32(p + 0);
    fs->groups[i].bg_inode_bitmap = rd_le32(p + 4);
    fs->groups[i].bg_inode_table = rd_le32(p + 8);
    fs->groups[i].bg_free_blocks_count = rd_le16(p + 12);
    fs->groups[i].bg_free_inodes_count = rd_le16(p + 14);
    fs->groups[i].bg_used_dirs_count = rd_le16(p + 16);
    fs->groups[i].bg_pad = rd_le16(p + 18);
  }
  kfree(raw);

  result = ext3_journal_load(fs);
  if (result < 0) {
    printk("ext3: mount refused: journal load failed for %s\n", device->name);
    kfree(fs->groups);
    kfree(fs);
    return false;
  }
  /* replay omitted in quick rebuild: refuse dirty journal */
  if (fs->journal.needs_recovery) {
    printk("ext3: mount refused: journal needs recovery on %s\n", device->name);
    kfree(fs->groups);
    kfree(fs);
    return false;
  }
  if ((fs->sb.s_feature_incompat & 0x0004U) != 0) { /* RECOVER */
    printk("ext3: mount refused: RECOVER feature set on %s (filesystem needs "
           "recovery)\n",
           device->name);
    kfree(fs->groups);
    kfree(fs);
    return false;
  }

  result = ext3_read_inode(fs, EXT3_ROOT_INO, &root_inode);
  if (result < 0) {
    kfree(fs->groups);
    kfree(fs);
    return false;
  }
  if ((root_inode.i_mode & 0xF000U) != EXT3_S_IFDIR) {
    kfree(fs->groups);
    kfree(fs);
    return false;
  }

  root = ext3_make_vnode(fs, EXT3_ROOT_INO, "/", 1, &root_inode);
  if (root == NULL) {
    kfree(fs->groups);
    kfree(fs);
    return false;
  }
  root->name[0] = '/';
  root->name[1] = '\0';
  root->parent = root;
  root->block = device;

  if (!vfs_mount(mount_path, root)) {
    struct ext3_node *en = ext3_node_of(root);
    ext3_cache_remove(fs, EXT3_ROOT_INO);
    (void)en;
    kfree(root);
    kfree(fs->groups);
    kfree(fs);
    return false;
  }

  printk("atto: ext3 mounted %s at %s\n", device->name, mount_path);
  return true;
}

/**
 * Check whether a block device starts with an ext3/3/4 superblock.
 *
 * The probe only reads the 1 KiB superblock at offset 1024; mount does the
 * full validation and rejects unknown incompatible features.
 */

static int ext3_read_block_phys(struct ext3_fs *fs, uint64_t block,
                                void *buffer) {
  uint64_t offset = block * (uint64_t)fs->block_size;
  int r = ext3_read_bytes(fs, offset, buffer, fs->block_size);
  if (r < 0)
    return r;
  if ((uint32_t)r != fs->block_size)
    return -EIO;
  return 0;
}
static int ext3_write_block_phys(struct ext3_fs *fs, uint64_t block,
                                 const void *buffer) {
  uint64_t offset = block * (uint64_t)fs->block_size;
  int r = ext3_write_bytes(fs, offset, buffer, fs->block_size);
  if (r < 0)
    return r;
  if ((uint32_t)r != fs->block_size)
    return -EIO;
  return 0;
}
static uint32_t ext3_bswap32(uint32_t v) {
  return ((v & 0xff) << 24) | ((v & 0xff00) << 8) | ((v & 0xff0000) >> 8) |
         ((v & 0xff000000) >> 24);
}
static uint32_t jbd2_rd32(const void *p) {
  return ext3_bswap32(rd_le32(p));
}
static void jbd2_wr32(void *p, uint32_t v) {
  wr_le32(p, ext3_bswap32(v));
}
static __attribute__((unused)) uint32_t
ext3_crc32c_maybe_unused(uint32_t crc, const void *buf, size_t len) {
  static const uint32_t poly = 0x1EDC6F41U;
  const uint8_t *p = (const uint8_t *)buf;
  size_t i;
  crc = ~crc;
  for (i = 0; i < len; i++) {
    uint32_t j;
    crc ^= p[i];
    for (j = 0; j < 8; j++)
      crc = (crc >> 1) ^ ((crc & 1U) ? poly : 0U);
  }
  return ~crc;
}

static int ext3_journal_read_block(struct ext3_fs *fs, uint32_t jblock,
                                   void *buffer) {
  struct ext3_inode *ji = &fs->journal.j_inode;
  uint32_t fs_block = 0;
  int r;
  if (jblock >= fs->journal.j_maxlen)
    return -EINVAL;
  r = ext3_get_block(fs, ji, fs->sb.s_journal_inum, jblock, false, &fs_block);
  if (r < 0)
    return r;
  if (fs_block == 0)
    return -EIO;
  return ext3_read_block_phys(fs, fs_block, buffer);
}
static int ext3_journal_write_block(struct ext3_fs *fs, uint32_t jblock,
                                    const void *buffer) {
  struct ext3_inode *ji = &fs->journal.j_inode;
  uint32_t fs_block = 0;
  int r;
  if (jblock >= fs->journal.j_maxlen)
    return -EINVAL;
  r = ext3_get_block(fs, ji, fs->sb.s_journal_inum, jblock, false, &fs_block);
  if (r < 0)
    return r;
  if (fs_block == 0)
    return -EIO;
  return ext3_write_block_phys(fs, fs_block, buffer);
}
static __attribute__((unused)) int
ext3_journal_write_super_maybe_unused(struct ext3_fs *fs) {
  uint8_t *buf = kmalloc(fs->block_size);
  int r;
  struct ext3_journal *j = &fs->journal;
  if (!buf)
    return -ENOMEM;
  r = ext3_journal_read_block(fs, 0, buf);
  if (r < 0) {
    memset(buf, 0, fs->block_size);
    jbd2_wr32(buf + 0, JBD2_MAGIC);
    jbd2_wr32(buf + 4, JBD2_BLOCKTYPE_SUPERBLOCK_V2);
    jbd2_wr32(buf + 12, j->j_blocksize);
    jbd2_wr32(buf + 16, j->j_maxlen);
    jbd2_wr32(buf + 20, j->j_first);
    memcpy(buf + 48, j->j_uuid, 16);
  }
  jbd2_wr32(buf + 24, j->j_sequence);
  jbd2_wr32(buf + 28, j->j_start);
  jbd2_wr32(buf + 32, 0);
  r = ext3_journal_write_block(fs, 0, buf);
  kfree(buf);
  return r;
}
static int ext3_journal_load(struct ext3_fs *fs) {
  struct ext3_journal *j = &fs->journal;
  uint8_t *buf;
  int r;
  uint32_t magic, bt, bs, maxl, first, seq, start;
  memset(j, 0, sizeof(*j));
  j->j_inum = fs->sb.s_journal_inum;
  if (j->j_inum == 0) {
    printk("ext3: no journal inode\n");
    return -EINVAL;
  }
  r = ext3_read_inode(fs, j->j_inum, &j->j_inode);
  if (r < 0) {
    printk("ext3: journal inode read failed\n");
    return r;
  }
  buf = kmalloc(fs->block_size);
  if (!buf)
    return -ENOMEM;
  {
    uint32_t b0 = 0;
    r = ext3_get_block(fs, &j->j_inode, j->j_inum, 0, false, &b0);
    if (r < 0 || b0 == 0) {
      kfree(buf);
      printk("ext3: journal superblock map failed\n");
      return r < 0 ? r : -EIO;
    }
    r = ext3_read_block_phys(fs, b0, buf);
    if (r < 0) {
      kfree(buf);
      return r;
    }
  }
  magic = jbd2_rd32(buf + 0);
  bt = jbd2_rd32(buf + 4);
  bs = jbd2_rd32(buf + 12);
  maxl = jbd2_rd32(buf + 16);
  first = jbd2_rd32(buf + 20);
  seq = jbd2_rd32(buf + 24);
  start = jbd2_rd32(buf + 28);
  j->j_feature_compat = jbd2_rd32(buf + 36);
  j->j_feature_incompat = jbd2_rd32(buf + 40);
  j->j_feature_ro_compat = jbd2_rd32(buf + 44);
  memcpy(j->j_uuid, buf + 48, 16);
  if (magic != JBD2_MAGIC || (bt != JBD2_BLOCKTYPE_SUPERBLOCK_V1 &&
                              bt != JBD2_BLOCKTYPE_SUPERBLOCK_V2)) {
    kfree(buf);
    printk("ext3: bad JBD2 superblock\n");
    return -EINVAL;
  }
  if (bs != fs->block_size || maxl < 16 || first < 1 || first >= maxl) {
    kfree(buf);
    printk("ext3: bad JBD2 geometry\n");
    return -EINVAL;
  }
  if ((j->j_feature_incompat &
       ~(JBD2_FEATURE_INCOMPAT_REVOKE | JBD2_FEATURE_INCOMPAT_CSUM_V2 |
         JBD2_FEATURE_INCOMPAT_CSUM_V3)) != 0) {
    kfree(buf);
    printk("ext3: unsupported JBD2 incompat 0x%lx\n",
           (unsigned long)j->j_feature_incompat);
    return -ENOSYS;
  }
  j->j_blocksize = bs;
  j->j_maxlen = maxl;
  j->j_first = first;
  j->j_sequence = seq;
  j->j_start = start;
  j->needs_recovery = (start != 0);
  j->ready = true;
  kfree(buf);
  printk("ext3: JBD2 ready seq=%u start=%u%s\n", (unsigned)seq, (unsigned)start,
         j->needs_recovery ? " (needs recovery)" : "");
  return 0;
}
static bool ext3_probe(struct block_device *device) {
  uint8_t raw[1024];
  uint32_t compat, incompat;
  if (device == NULL)
    return false;
  if (block_read_bytes(device, EXT3_SUPER_OFFSET, raw, sizeof(raw)) < 0)
    return false;
  if (rd_le16(raw + 56) != 0xEF53U)
    return false;
  compat = rd_le32(raw + 92);
  incompat = rd_le32(raw + 96);
  if ((compat & 0x0004U) == 0)
    return false; /* has_journal */
  if ((incompat & ~0x0006U) != 0)
    return false;
  return true;
}

const struct fs_driver ext3_fs_driver = {
    .name = "ext3",
    .probe = ext3_probe,
    .mount = ext3_mount,
};
