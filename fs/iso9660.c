/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/block.h>
#include <atto/errno.h>
#include <atto/fs.h>
#include <atto/iso9660.h>
#include <atto/page_cache.h>
#include <atto/phys.h>
#include <atto/printk.h>
#include <atto/slab.h>
#include <atto/string.h>
#include <atto/vfs.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define ISO9660_SECTOR_SIZE 2048U
#define ISO9660_PVD_SECTOR 16U

struct iso9660_fs {
  struct block_device *device;
  uint32_t block_size;
  uint32_t volume_blocks;
  uint32_t root_extent_lba;
  uint32_t root_data_len;
  bool joliet;
};

struct iso9660_node {
  struct iso9660_fs *fs;
  uint32_t extent_lba;
  uint32_t data_len;
  uint32_t mode;
  uint32_t uid;
  uint32_t gid;
  bool is_dir;
  struct page_cache_readahead ra;
};

static const struct vfs_ops iso9660_ops;

static int iso9660_read_bytes(struct iso9660_fs *fs, uint64_t offset,
                              void *buffer, size_t size) {
  return block_read_bytes(fs->device, offset, buffer, size);
}

static bool iso9660_valid_extent(struct iso9660_fs *fs, uint32_t lba,
                                 uint32_t len) {
  uint64_t start;
  uint64_t end;
  uint64_t volume_end;

  if (fs->block_size == 0)
    return false;

  start = (uint64_t)lba * (uint64_t)fs->block_size;
  end = start + (uint64_t)len;
  volume_end = (uint64_t)fs->volume_blocks * (uint64_t)fs->block_size;

  if (end < start)
    return false;
  if (fs->volume_blocks != 0 && end > volume_end)
    return false;
  if (end > fs->device->sectors * (uint64_t)fs->device->sector_size)
    return false;
  return true;
}

static int iso9660_read_extent(struct iso9660_fs *fs, uint32_t lba,
                               uint32_t len, void *buffer) {
  uint64_t offset;

  if (!iso9660_valid_extent(fs, lba, len))
    return -EIO;
  offset = (uint64_t)lba * (uint64_t)fs->block_size;
  return iso9660_read_bytes(fs, offset, buffer, len);
}

static struct vfs_node *
iso9660_make_node(struct iso9660_fs *fs, const char *name, size_t name_len,
                  const struct iso9660_dir_record *rec) {
  struct iso9660_node *in;
  struct vfs_node *node;
  enum vfs_type type;

  type = (rec->flags & 0x02U) ? VFS_DIR : VFS_FILE;
  node = vfs_alloc_node(type, &iso9660_ops, NULL);
  if (node == NULL)
    return NULL;

  in = kmalloc(sizeof(*in));
  if (in == NULL) {
    kfree(node);
    return NULL;
  }
  memset(in, 0, sizeof(*in));
  in->fs = fs;
  in->extent_lba = rec->extent_lba;
  in->data_len = rec->data_len;
  in->is_dir = (type == VFS_DIR);
  in->mode = rec->has_mode ? rec->mode : ((rec->flags & 0x02U) ? 0555U : 0444U);
  in->uid = rec->uid;
  in->gid = rec->gid;

  if (name_len >= VFS_NAME_SIZE)
    name_len = VFS_NAME_SIZE - 1;
  memcpy(node->name, name, name_len);
  node->name[name_len] = '\0';
  node->size = rec->data_len;
  node->mode = in->mode;
  node->uid = in->uid;
  node->gid = in->gid;
  node->read_only = true;
  node->private_data = in;
  return node;
}

static struct iso9660_node *iso9660_node_of(struct vfs_node *node) {
  if (node == NULL)
    return NULL;
  return (struct iso9660_node *)node->private_data;
}

static bool iso9660_name_eq(const char *a, size_t a_len, const char *b) {
  size_t i;
  size_t b_len = strlen(b);

  if (a_len != b_len)
    return false;
  for (i = 0; i < a_len; i++) {
    char ca = a[i];
    char cb = b[i];

    if (ca >= 'A' && ca <= 'Z')
      ca = (char)(ca - 'A' + 'a');
    if (cb >= 'A' && cb <= 'Z')
      cb = (char)(cb - 'A' + 'a');
    if (ca != cb)
      return false;
  }
  return true;
}

static int iso9660_iter_dir(struct iso9660_fs *fs, uint32_t extent_lba,
                            uint32_t data_len, uint64_t want_index,
                            struct iso9660_dir_record *out) {
  uint8_t *buf;
  size_t offset = 0;
  uint64_t index = 0;
  int result;

  if (fs == NULL || out == NULL)
    return -EINVAL;
  if (!iso9660_valid_extent(fs, extent_lba, data_len))
    return -EIO;
  if (data_len == 0)
    return -ENOENT;

  buf = kmalloc(data_len);
  if (buf == NULL)
    return -ENOMEM;
  result = iso9660_read_extent(fs, extent_lba, data_len, buf);
  if (result < 0) {
    kfree(buf);
    return result;
  }

  while (offset < data_len) {
    struct iso9660_dir_record rec;
    size_t rec_len = 0;
    size_t sector_off = offset % fs->block_size;
    int r;

    if (sector_off == 0 && data_len - offset < fs->block_size) {
      /* last partial sector is not expected, but be safe */
    }

    r = iso9660_parse_dir_record(buf, data_len, offset, &rec, &rec_len,
                                 fs->joliet);
    if (r == -EAGAIN) {
      /* zero padding to next sector */
      size_t next = (offset / fs->block_size + 1) * fs->block_size;
      if (next <= offset)
        break;
      offset = next;
      continue;
    }
    if (r < 0) {
      kfree(buf);
      return -EIO;
    }

    offset += rec_len;
    if (iso9660_name_is_dot(&rec))
      continue;
    if (rec.name_len == 0)
      continue;

    if (index == want_index) {
      *out = rec;
      kfree(buf);
      return 0;
    }
    index++;
  }

  kfree(buf);
  return -ENOENT;
}

static struct vfs_node *iso9660_lookup_op(struct vfs_node *dir,
                                          const char *name, size_t length) {
  struct iso9660_node *dn = iso9660_node_of(dir);
  uint8_t *buf;
  size_t offset = 0;
  int result;

  if (dn == NULL || !dn->is_dir)
    return NULL;
  if (!iso9660_valid_extent(dn->fs, dn->extent_lba, dn->data_len))
    return NULL;

  buf = kmalloc(dn->data_len);
  if (buf == NULL)
    return NULL;
  result = iso9660_read_extent(dn->fs, dn->extent_lba, dn->data_len, buf);
  if (result < 0) {
    kfree(buf);
    return NULL;
  }

  while (offset < dn->data_len) {
    struct iso9660_dir_record rec;
    size_t rec_len = 0;
    int r;

    r = iso9660_parse_dir_record(buf, dn->data_len, offset, &rec, &rec_len,
                                 dn->fs->joliet);
    if (r == -EAGAIN) {
      size_t next = (offset / dn->fs->block_size + 1) * dn->fs->block_size;
      if (next <= offset)
        break;
      offset = next;
      continue;
    }
    if (r < 0)
      break;

    offset += rec_len;
    if (iso9660_name_is_dot(&rec) || rec.name_len == 0)
      continue;

    if (iso9660_name_eq(name, length, rec.name)) {
      struct vfs_node *node =
          iso9660_make_node(dn->fs, rec.name, rec.name_len, &rec);

      kfree(buf);
      if (node != NULL)
        node->parent = dir;
      return node;
    }
  }

  kfree(buf);
  return NULL;
}

static int iso9660_file_read(struct iso9660_node *in, void *buffer, size_t size,
                             size_t offset) {
  uint64_t avail;
  uint64_t start;

  if (offset >= in->data_len)
    return 0;
  if (!iso9660_valid_extent(in->fs, in->extent_lba, in->data_len))
    return -EIO;
  avail = (uint64_t)in->data_len - (uint64_t)offset;
  if ((uint64_t)size > avail)
    size = (size_t)avail;
  start = (uint64_t)in->extent_lba * (uint64_t)in->fs->block_size +
          (uint64_t)offset;
  return iso9660_read_bytes(in->fs, start, buffer, size);
}

static int iso9660_cache_load(void *context, const void *owner, uint64_t index,
                              void *page) {
  struct iso9660_node *in = context;
  int result;

  (void)owner;
  result = iso9660_file_read(in, page, ATTO_PAGE_SIZE, index * ATTO_PAGE_SIZE);
  return result < 0 ? result : 0;
}

static int iso9660_read_op(struct vfs_node *node, void *buffer, size_t size,
                           size_t offset) {
  struct iso9660_node *in = iso9660_node_of(node);
  struct page_cache *cache;
  size_t done = 0;

  if (in == NULL)
    return -EINVAL;
  if (in->is_dir)
    return -EISDIR;
  if (size == 0 || offset >= in->data_len)
    return 0;
  if ((uint64_t)size > (uint64_t)in->data_len - (uint64_t)offset)
    size = (size_t)((uint64_t)in->data_len - (uint64_t)offset);

  cache = page_cache_kernel();
  if (cache == NULL)
    return iso9660_file_read(in, buffer, size, offset);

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

      page = page_cache_get_page(cache, node, page_index, iso9660_cache_load,
                                 in, &error);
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
                         ((uint64_t)in->data_len + ATTO_PAGE_SIZE - 1) /
                             ATTO_PAGE_SIZE,
                         &in->ra, iso9660_cache_load, in);
  }
  return (int)done;
}

static bool iso9660_stat_op(struct vfs_node *node, struct atto_stat *result) {
  struct iso9660_node *in = iso9660_node_of(node);

  if (in == NULL || result == NULL)
    return false;

  result->size = in->data_len;
  result->mode = in->mode;
  result->uid = in->uid;
  result->gid = in->gid;
  result->type = in->is_dir ? ATTO_STAT_DIR : ATTO_STAT_FILE;
  result->pad = 0;
  result->ino = (uint64_t)(uintptr_t)in;
  result->dev = (uint64_t)(uintptr_t)in->fs;
  return true;
}

static int iso9660_readdir_op(struct vfs_node *dir, size_t index, char *name,
                              size_t name_size, enum vfs_type *type) {
  struct iso9660_node *dn = iso9660_node_of(dir);
  struct iso9660_dir_record rec;
  size_t nlen;
  int result;

  if (dn == NULL || !dn->is_dir)
    return -ENOTDIR;
  if (name == NULL || name_size == 0 || type == NULL)
    return -EINVAL;

  result = iso9660_iter_dir(dn->fs, dn->extent_lba, dn->data_len, index, &rec);
  if (result < 0)
    return result;

  nlen = rec.name_len;
  if (nlen >= name_size)
    nlen = name_size - 1;
  memcpy(name, rec.name, nlen);
  name[nlen] = '\0';
  *type = (rec.flags & 0x02U) ? VFS_DIR : VFS_FILE;
  return 0;
}

static void iso9660_destroy_op(struct vfs_node *node) {
  struct iso9660_node *in = iso9660_node_of(node);

  if (in == NULL)
    return;
  {
    struct page_cache *cache = page_cache_kernel();

    if (cache != NULL)
      page_cache_invalidate_owner(cache, node);
  }
  kfree(in);
  node->private_data = NULL;
}

static int iso9660_write_ro(struct vfs_node *node, const void *buffer,
                            size_t size, size_t offset) {
  (void)node;
  (void)buffer;
  (void)size;
  (void)offset;
  return -EROFS;
}

static int iso9660_create_ro(struct vfs_node *dir, const char *name,
                             enum vfs_type type, uint32_t mode,
                             struct vfs_node **result) {
  (void)dir;
  (void)name;
  (void)type;
  (void)mode;
  (void)result;
  return -EROFS;
}

static int iso9660_unlink_ro(struct vfs_node *dir, const char *name) {
  (void)dir;
  (void)name;
  return -EROFS;
}

static const struct vfs_ops iso9660_ops = {
    .lookup = iso9660_lookup_op,
    .read = iso9660_read_op,
    .write = iso9660_write_ro,
    .create = iso9660_create_ro,
    .unlink = iso9660_unlink_ro,
    .stat = iso9660_stat_op,
    .readdir = iso9660_readdir_op,
    .destroy = iso9660_destroy_op,
};

static int iso9660_read_sector(struct block_device *device, uint32_t lba,
                               uint8_t *sector) {
  uint64_t offset = (uint64_t)lba * (uint64_t)ISO9660_SECTOR_SIZE;
  int result = block_read_bytes(device, offset, sector, ISO9660_SECTOR_SIZE);

  if (result < 0)
    return result;
  if ((uint32_t)result != ISO9660_SECTOR_SIZE)
    return -EIO;
  return 0;
}

bool iso9660_probe(struct block_device *device) {
  uint8_t sector[ISO9660_SECTOR_SIZE];
  int result;

  if (device == NULL)
    return false;
  result = iso9660_read_sector(device, ISO9660_PVD_SECTOR, sector);
  if (result < 0)
    return false;
  return sector[0] == 1 && memcmp(sector + 1, "CD001", 5) == 0;
}

static bool iso9660_is_joliet_svd(const uint8_t *sector) {
  const uint8_t *esc;

  if (sector[0] != 2)
    return false;
  if (memcmp(sector + 1, "CD001", 5) != 0)
    return false;

  esc = sector + 88;
  /* %/@, %/C, %/E */
  if (esc[0] == '%' && esc[1] == '/' &&
      (esc[2] == '@' || esc[2] == 'C' || esc[2] == 'E'))
    return true;
  return false;
}

bool iso9660_mount(struct block_device *device, const char *mount_path) {
  struct iso9660_fs *fs;
  struct iso9660_pvd pvd;
  struct iso9660_dir_record root_rec;
  struct vfs_node *root;
  uint8_t sector[ISO9660_SECTOR_SIZE];
  uint32_t lba;
  bool have_pvd = false;
  bool have_joliet = false;
  uint8_t joliet_root[34];
  int result;

  if (device == NULL || mount_path == NULL)
    return false;

  for (lba = ISO9660_PVD_SECTOR; lba < ISO9660_PVD_SECTOR + 32; lba++) {
    result = iso9660_read_sector(device, lba, sector);
    if (result < 0)
      return false;

    if (memcmp(sector + 1, "CD001", 5) != 0)
      return false;

    if (sector[0] == 1) {
      if (iso9660_parse_pvd(sector, &pvd) < 0)
        return false;
      have_pvd = true;
    } else if (iso9660_is_joliet_svd(sector)) {
      /* Validate Joliet root record and logical block size. */
      uint32_t bs = iso9660_rd_u16_both(sector + 128);
      uint32_t root_len = iso9660_rd_u32_both(sector + 156 + 10);
      uint32_t root_ext = iso9660_rd_u32_both(sector + 156 + 2);

      if (bs == 512 || bs == 1024 || bs == 2048 || bs == 4096) {
        if (root_len != 0 && root_ext != 0) {
          memcpy(joliet_root, sector + 156, sizeof(joliet_root));
          have_joliet = true;
          /* Use Joliet's logical block size/space if sane. */
          pvd.logical_block_size = bs;
          pvd.root_extent_lba = root_ext;
          pvd.root_data_len = root_len;
          pvd.volume_space_size = iso9660_rd_u32_both(sector + 80);
        }
      }
    } else if (sector[0] == 255) {
      break;
    }
  }

  if (!have_pvd)
    return false;

  fs = kmalloc(sizeof(*fs));
  if (fs == NULL)
    return false;
  memset(fs, 0, sizeof(*fs));
  fs->device = device;
  fs->block_size = pvd.logical_block_size;
  fs->volume_blocks = pvd.volume_space_size;
  fs->root_extent_lba = pvd.root_extent_lba;
  fs->root_data_len = pvd.root_data_len;
  fs->joliet = have_joliet;

  /* Validate root extent against device. */
  if (!iso9660_valid_extent(fs, fs->root_extent_lba, fs->root_data_len)) {
    kfree(fs);
    return false;
  }

  /* Parse root directory record from the chosen descriptor. */
  {
    const uint8_t *rr = sector; /* unused; build from fields */
    uint8_t root_raw[34];

    memset(root_raw, 0, sizeof(root_raw));
    root_raw[0] = 34;
    /* extent */
    root_raw[2] = (uint8_t)(fs->root_extent_lba & 0xFFU);
    root_raw[3] = (uint8_t)((fs->root_extent_lba >> 8) & 0xFFU);
    root_raw[4] = (uint8_t)((fs->root_extent_lba >> 16) & 0xFFU);
    root_raw[5] = (uint8_t)((fs->root_extent_lba >> 24) & 0xFFU);
    root_raw[6] = root_raw[5];
    root_raw[7] = root_raw[4];
    root_raw[8] = root_raw[3];
    root_raw[9] = root_raw[2];
    /* data len */
    root_raw[10] = (uint8_t)(fs->root_data_len & 0xFFU);
    root_raw[11] = (uint8_t)((fs->root_data_len >> 8) & 0xFFU);
    root_raw[12] = (uint8_t)((fs->root_data_len >> 16) & 0xFFU);
    root_raw[13] = (uint8_t)((fs->root_data_len >> 24) & 0xFFU);
    root_raw[14] = root_raw[13];
    root_raw[15] = root_raw[12];
    root_raw[16] = root_raw[11];
    root_raw[17] = root_raw[10];
    root_raw[25] = 0x02; /* directory */
    root_raw[32] = 1;
    root_raw[33] = 0;
    (void)rr;
    (void)have_joliet;
    (void)joliet_root;

    {
      size_t rec_len = 0;
      int r = iso9660_parse_dir_record(root_raw, sizeof(root_raw), 0, &root_rec,
                                       &rec_len, false);
      if (r < 0) {
        kfree(fs);
        return false;
      }
    }
  }

  root = iso9660_make_node(fs, "/", 1, &root_rec);
  if (root == NULL) {
    kfree(fs);
    return false;
  }
  root->name[0] = '/';
  root->name[1] = '\0';
  root->parent = root;

  if (!vfs_mount(mount_path, root)) {
    /* mount failure: nodes leak in this simple implementation */
    kfree(fs);
    return false;
  }

  printk("atto: iso9660 mounted %s at %s%s root=%u/%u bs=%u\n", device->name,
         mount_path, fs->joliet ? " (joliet)" : "", fs->root_extent_lba,
         fs->root_data_len, fs->block_size);
  return true;
}

const struct fs_driver iso9660_fs_driver = {
    .name = "iso9660",
    .probe = iso9660_probe,
    .mount = iso9660_mount,
};
