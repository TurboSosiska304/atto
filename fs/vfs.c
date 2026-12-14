/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/block.h>
#include <atto/capability.h>
#include <atto/errno.h>
#include <atto/fault_inject.h>
#include <atto/page_cache.h>
#include <atto/slab.h>
#include <atto/spinlock.h>
#include <atto/string.h>
#include <atto/vfs.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define VFS_MAX_FILE_SIZE (512 * 1024)
#define VFS_MAX_PATH_SIZE 128

static struct vfs_node *root;
static struct spinlock vfs_lock = SPINLOCK_INIT("vfs");

#define VFS_MOUNT_PATH_SIZE 64

struct vfs_mount {
  struct vfs_node *root;
  char path[VFS_MOUNT_PATH_SIZE];
  struct vfs_mount *next;
};

static struct vfs_mount *mounts;
static const struct vfs_ops ram_ops;

static bool split_path(const char *path, char *parent_path, size_t parent_size,
                       const char **name, size_t *name_length) {
  const char *end;
  const char *start;
  size_t length;
  size_t parent_length;

  if (path == NULL || path[0] != '/')
    return false;

  end = path + strlen(path);
  while (end > path && end[-1] == '/')
    end--;

  start = end;
  while (start > path && start[-1] != '/')
    start--;

  length = (size_t)(end - start);
  if (length == 0 || length >= VFS_NAME_SIZE)
    return false;

  parent_length = (size_t)(start - path);
  if (parent_length == 0 || parent_length >= parent_size)
    return false;

  memcpy(parent_path, path, parent_length);
  parent_path[parent_length] = '\0';

  *name = start;
  *name_length = length;
  return true;
}

struct vfs_node *vfs_alloc_node(enum vfs_type type, const struct vfs_ops *ops,
                                void *private_data) {
  struct vfs_node *node;
  if (fault_inject_should_fail(FAULT_INJECT_VFS))
    return NULL;
  node = kmalloc(sizeof(*node));

  if (node == NULL)
    return NULL;

  memset(node, 0, sizeof(*node));
  node->type = type;
  node->ops = ops;
  node->private_data = private_data;
  node->mode = type == VFS_DIR ? 0755 : 0644;
  return node;
}

void vfs_free_node(struct vfs_node *node) {
  if (node == NULL)
    return;

  if (node->ops != NULL && node->ops->destroy != NULL)
    node->ops->destroy(node);
  kfree(node);
}

static struct vfs_node *ram_lookup(struct vfs_node *dir, const char *name,
                                   size_t length) {
  struct vfs_node *child;

  if (dir == NULL || dir->type != VFS_DIR)
    return NULL;

  for (child = dir->children; child != NULL; child = child->next) {
    if (strlen(child->name) == length && memcmp(child->name, name, length) == 0)
      return child;
  }

  return NULL;
}

static int ram_read(struct vfs_node *node, void *buffer, size_t size,
                    size_t offset) {
  size_t available;

  if (node->type != VFS_FILE)
    return -EISDIR;
  if (size == 0 || offset >= node->size)
    return 0;
  if (node->data == NULL)
    return -EIO;

  available = node->size - offset;
  if (size > available)
    size = available;

  memcpy(buffer, (const uint8_t *)node->data + offset, size);
  return (int)size;
}

static int ram_write(struct vfs_node *node, const void *buffer, size_t size,
                     size_t offset) {
  size_t new_size;

  if (node->type != VFS_FILE)
    return -EISDIR;
  if (node->read_only)
    return -EROFS;
  if (size == 0)
    return 0;
  if (size > VFS_MAX_FILE_SIZE || offset > VFS_MAX_FILE_SIZE ||
      size > VFS_MAX_FILE_SIZE - offset)
    return -ENOSPC;

  new_size = offset + size;

  if (new_size > node->size) {
    void *new_data = kmalloc(new_size);

    if (new_data == NULL)
      return -ENOMEM;

    memset(new_data, 0, new_size);
    if (node->data != NULL && node->size != 0)
      memcpy(new_data, node->data, node->size);

    if (node->data != NULL)
      kfree(node->data);

    node->data = new_data;
    node->size = new_size;
  }

  memcpy((uint8_t *)node->data + offset, buffer, size);
  return (int)size;
}

static int ram_create(struct vfs_node *dir, const char *name,
                      enum vfs_type type, uint32_t mode,
                      struct vfs_node **result) {
  struct vfs_node *node;
  size_t length;

  if (dir == NULL || dir->type != VFS_DIR)
    return -ENOTDIR;

  length = strlen(name);
  if (length == 0 || length >= VFS_NAME_SIZE)
    return -EINVAL;
  if (ram_lookup(dir, name, length) != NULL)
    return -EEXIST;

  node = vfs_alloc_node(type, &ram_ops, NULL);
  if (node == NULL)
    return -ENOMEM;

  memcpy(node->name, name, length);
  node->name[length] = '\0';
  node->parent = dir;
  node->mode = mode != 0 ? (mode & 07777) : (type == VFS_DIR ? 0755 : 0644);
  node->next = dir->children;
  dir->children = node;

  if (result != NULL)
    *result = node;
  return 0;
}

static int ram_unlink(struct vfs_node *dir, const char *name) {
  struct vfs_node *node;
  struct vfs_node **link;
  size_t length;

  if (dir == NULL || dir->type != VFS_DIR)
    return -ENOTDIR;

  length = strlen(name);
  node = ram_lookup(dir, name, length);
  if (node == NULL)
    return -ENOENT;
  if (node->read_only)
    return -EROFS;
  if (node->type == VFS_DIR && node->children != NULL)
    return -ENOTEMPTY;

  link = &dir->children;
  while (*link != NULL && *link != node)
    link = &(*link)->next;
  if (*link != node)
    return -ENOENT;
  *link = node->next;

  vfs_free_node(node);
  return 0;
}

static int ram_truncate(struct vfs_node *node, uint64_t size) {
  uint8_t *new_data;

  if (node == NULL || node->type != VFS_FILE)
    return -EISDIR;
  if (node->read_only)
    return -EROFS;
  if (size > VFS_MAX_FILE_SIZE)
    return -ENOSPC;

  if (size == node->size)
    return 0;

  new_data = NULL;
  if (size != 0) {
    new_data = kmalloc((size_t)size);
    if (new_data == NULL)
      return -ENOMEM;
    memset(new_data, 0, (size_t)size);
    if (node->data != NULL && node->size != 0) {
      size_t copy = node->size < (size_t)size ? node->size : (size_t)size;
      memcpy(new_data, node->data, copy);
    }
  }

  if (node->data != NULL)
    kfree(node->data);
  node->data = new_data;
  node->size = (size_t)size;
  return 0;
}
static int ram_rename(struct vfs_node *old_dir, const char *old_name,
                      struct vfs_node *new_dir, const char *new_name) {
  struct vfs_node *node;
  struct vfs_node **link;
  struct vfs_node *target;
  size_t length;

  if (old_dir == NULL || new_dir == NULL || old_name == NULL ||
      new_name == NULL)
    return -EINVAL;
  if (old_dir->type != VFS_DIR || new_dir->type != VFS_DIR)
    return -ENOTDIR;
  length = strlen(old_name);
  node = ram_lookup(old_dir, old_name, length);
  if (node == NULL)
    return -ENOENT;
  if (node->read_only || old_dir->read_only || new_dir->read_only)
    return -EROFS;
  if (strlen(new_name) >= sizeof(node->name))
    return -ENAMETOOLONG;
  if (node->type == VFS_DIR && strlen(new_name) >= VFS_NAME_SIZE)
    return -ENAMETOOLONG;

  target = ram_lookup(new_dir, new_name, strlen(new_name));
  if (target != NULL) {
    if (target == node)
      return 0;
    if (target->type == VFS_DIR && target->children != NULL)
      return -ENOTEMPTY;
    {
      int result = ram_unlink(new_dir, new_name);

      if (result < 0)
        return result;
    }
  }

  link = &old_dir->children;
  while (*link != NULL && *link != node)
    link = &(*link)->next;
  if (*link != node)
    return -ENOENT;
  *link = node->next;

  memset(node->name, 0, sizeof(node->name));
  memcpy(node->name, new_name, strlen(new_name));
  node->parent = new_dir;
  node->next = new_dir->children;
  new_dir->children = node;
  return 0;
}

static int ram_symlink(struct vfs_node *dir, const char *name,
                       const char *target) {
  struct vfs_node *node;
  size_t name_length;
  size_t target_length;
  char *copy;

  if (dir == NULL || dir->type != VFS_DIR)
    return -ENOTDIR;
  if (dir->read_only)
    return -EROFS;

  name_length = strlen(name);
  target_length = strlen(target);
  if (name_length == 0 || name_length >= VFS_NAME_SIZE)
    return -EINVAL;
  if (target_length == 0)
    return -EINVAL;
  if (ram_lookup(dir, name, name_length) != NULL)
    return -EEXIST;

  copy = kmalloc(target_length + 1);
  if (copy == NULL)
    return -ENOMEM;
  memcpy(copy, target, target_length + 1);

  node = vfs_alloc_node(VFS_SYMLINK, &ram_ops, NULL);
  if (node == NULL) {
    kfree(copy);
    return -ENOMEM;
  }

  memcpy(node->name, name, name_length);
  node->name[name_length] = '\0';
  node->parent = dir;
  node->mode = 0777;
  node->data = copy;
  node->size = target_length;
  node->next = dir->children;
  dir->children = node;
  return 0;
}

static int ram_readlink(struct vfs_node *node, char *buffer, size_t size) {
  size_t length;

  if (node == NULL || node->type != VFS_SYMLINK)
    return -EINVAL;
  if (buffer == NULL || size == 0)
    return -EINVAL;
  if (node->data == NULL)
    return -EIO;

  length = node->size;
  if (length > size)
    length = size;
  memcpy(buffer, node->data, length);
  return (int)length;
}

static bool ram_stat(struct vfs_node *node, struct atto_stat *result) {
  result->size = node->size;
  result->mode = node->mode;
  result->uid = node->uid;
  result->gid = node->gid;
  if (node->type == VFS_DIR)
    result->type = ATTO_STAT_DIR;
  else if (node->type == VFS_BLOCK)
    result->type = ATTO_STAT_BLOCK;
  else if (node->type == VFS_SYMLINK)
    result->type = ATTO_STAT_SYMLINK;
  else
    result->type = ATTO_STAT_FILE;
  result->pad = 0;
  result->ino = (uint64_t)(uintptr_t)node;
  result->dev = 1;
  return true;
}

static void ram_destroy(struct vfs_node *node) {
  if (!node->read_only && node->data != NULL) {
    kfree(node->data);
    node->data = NULL;
  }
}

static const struct vfs_ops ram_ops = {
    .fs_type = "ramfs",
    .lookup = ram_lookup,
    .read = ram_read,
    .write = ram_write,
    .create = ram_create,
    .unlink = ram_unlink,
    .rename = ram_rename,
    .truncate = ram_truncate,
    .stat = ram_stat,
    .destroy = ram_destroy,
    .symlink = ram_symlink,
    .readlink = ram_readlink,
};

bool vfs_init(void) {
  root = vfs_alloc_node(VFS_DIR, &ram_ops, NULL);
  if (root == NULL)
    return false;

  root->name[0] = '/';
  root->name[1] = '\0';
  root->mode = 0755;
  return true;
}

struct vfs_node *vfs_root(void) {
  return root;
}

static struct vfs_node *follow_mount(struct vfs_node *node) {
  if (node != NULL && node->mount_root != NULL)
    return node->mount_root;
  return node;
}

static int vfs_readlink_node_unlocked(struct vfs_node *node, char *buffer,
                                      size_t size) {
  if (node == NULL || node->type != VFS_SYMLINK)
    return -EINVAL;
  if (node->ops == NULL || node->ops->readlink == NULL)
    return -EOPNOTSUPP;
  return node->ops->readlink(node, buffer, size);
}

static bool vfs_normalize_path(const char *path, char *output, size_t size) {
  const char *parts[32];
  size_t lengths[32];
  size_t count = 0;
  const char *cursor = path;
  size_t position = 0;
  size_t index;

  while (*cursor != '\0') {
    const char *start;
    size_t length;

    while (*cursor == '/')
      cursor++;
    if (*cursor == '\0')
      break;

    start = cursor;
    while (*cursor != '\0' && *cursor != '/')
      cursor++;
    length = (size_t)(cursor - start);

    if (length == 1 && start[0] == '.')
      continue;
    if (length == 2 && start[0] == '.' && start[1] == '.') {
      if (count != 0)
        count--;
      continue;
    }
    if (count == 32)
      return false;
    parts[count] = start;
    lengths[count] = length;
    count++;
  }

  if (size < 2)
    return false;
  output[position++] = '/';
  for (index = 0; index < count; index++) {
    if (position > 1) {
      if (position + 1 >= size)
        return false;
      output[position++] = '/';
    }
    if (position + lengths[index] >= size)
      return false;
    memcpy(output + position, parts[index], lengths[index]);
    position += lengths[index];
  }
  output[position] = '\0';
  return true;
}

static int vfs_lookup_node_unlocked(const char *path, bool follow_last,
                                    struct vfs_node **result) {
  char resolved[VFS_MAX_PATH_SIZE];
  char dir_path[VFS_MAX_PATH_SIZE];
  struct vfs_node *node = root;
  const char *cursor;
  size_t path_length;
  int depth = 0;

  if (result != NULL)
    *result = NULL;
  if (root == NULL || path == NULL || path[0] == '\0')
    return -ENOENT;

  path_length = strlen(path);
  if (path_length >= sizeof(resolved))
    return -ENAMETOOLONG;
  memcpy(resolved, path, path_length + 1);

  dir_path[0] = '/';
  dir_path[1] = '\0';
  cursor = resolved;

  while (*cursor == '/')
    cursor++;

  while (*cursor != '\0') {
    char name[VFS_NAME_SIZE];
    char current_dir[VFS_MAX_PATH_SIZE];
    const char *start = cursor;
    const char *remaining;
    size_t length = 0;
    bool last;

    while (cursor[length] != '\0' && cursor[length] != '/')
      length++;

    if (length >= sizeof(name))
      return -ENAMETOOLONG;
    memcpy(name, start, length);
    name[length] = '\0';

    remaining = start + length;
    while (*remaining == '/')
      remaining++;
    last = (*remaining == '\0');

    {
      size_t dir_len = strlen(dir_path);
      if (dir_len >= sizeof(current_dir))
        return -ENAMETOOLONG;
      memcpy(current_dir, dir_path, dir_len + 1);
    }

    if (node->mount_root != NULL)
      node = node->mount_root;
    if (node->type != VFS_DIR || node->ops == NULL || node->ops->lookup == NULL)
      return -ENOTDIR;

    node = node->ops->lookup(node, name, length);
    if (node == NULL)
      return -ENOENT;

    if (node->mount_root != NULL)
      node = node->mount_root;

    if (node->type == VFS_SYMLINK && (!last || follow_last)) {
      char target[VFS_MAX_PATH_SIZE];
      char combined[VFS_MAX_PATH_SIZE];
      char next[VFS_MAX_PATH_SIZE];
      int link_length;
      size_t remaining_length;
      size_t base_length;
      size_t next_length;

      if (depth >= VFS_SYMLOOP_MAX)
        return -ELOOP;
      depth++;

      link_length =
          vfs_readlink_node_unlocked(node, target, sizeof(target) - 1);
      if (link_length < 0)
        return link_length;
      target[link_length] = '\0';

      remaining_length = strlen(remaining);
      if (target[0] == '/') {
        base_length = (size_t)link_length;
        if (base_length >= sizeof(combined))
          return -ENAMETOOLONG;
        memcpy(combined, target, base_length + 1);
      } else {
        size_t dir_len = strlen(current_dir);

        if (dir_len + 1 + (size_t)link_length + 1 >= sizeof(combined))
          return -ENAMETOOLONG;
        memcpy(combined, current_dir, dir_len);
        base_length = dir_len;
        if (base_length == 0 || combined[base_length - 1] != '/')
          combined[base_length++] = '/';
        memcpy(combined + base_length, target, (size_t)link_length + 1);
      }

      next_length = strlen(combined);
      if (remaining_length != 0) {
        if (next_length + 1 + remaining_length >= sizeof(next))
          return -ENAMETOOLONG;
        memcpy(next, combined, next_length);
        if (next_length == 0 || next[next_length - 1] != '/')
          next[next_length++] = '/';
        memcpy(next + next_length, remaining, remaining_length);
        next_length += remaining_length;
        next[next_length] = '\0';
      } else {
        if (next_length >= sizeof(next))
          return -ENAMETOOLONG;
        memcpy(next, combined, next_length + 1);
      }

      if (!vfs_normalize_path(next, resolved, sizeof(resolved)))
        return -ENAMETOOLONG;

      node = root;
      dir_path[0] = '/';
      dir_path[1] = '\0';
      cursor = resolved;
      while (*cursor == '/')
        cursor++;
      continue;
    }

    /* Advance directory path when descending into a directory. */
    if (!last) {
      size_t dir_len = strlen(current_dir);
      size_t pos = dir_len;

      if (pos + 1 + length + 1 >= sizeof(dir_path))
        return -ENAMETOOLONG;
      memcpy(dir_path, current_dir, dir_len);
      if (pos > 1)
        dir_path[pos++] = '/';
      else
        pos = 1;
      dir_path[0] = '/';
      memcpy(dir_path + pos, name, length);
      dir_path[pos + length] = '\0';
    }

    cursor = remaining;
  }

  if (node != NULL && node->mount_root != NULL)
    node = node->mount_root;
  if (result != NULL)
    *result = node;
  return 0;
}

static struct vfs_node *vfs_lookup_unlocked(const char *path) {
  struct vfs_node *node = NULL;

  if (vfs_lookup_node_unlocked(path, true, &node) < 0)
    return NULL;
  return node;
}

struct vfs_node *vfs_lookup(const char *path) {
  uint64_t flags = spin_lock_irqsave(&vfs_lock);
  struct vfs_node *node = NULL;

  (void)vfs_lookup_node_unlocked(path, true, &node);
  spin_unlock_irqrestore(&vfs_lock, flags);
  return node;
}

struct vfs_node *vfs_lookup_nofollow(const char *path) {
  uint64_t flags = spin_lock_irqsave(&vfs_lock);
  struct vfs_node *node = NULL;

  (void)vfs_lookup_node_unlocked(path, false, &node);
  spin_unlock_irqrestore(&vfs_lock, flags);
  return node;
}

struct vfs_node *vfs_create_mode(const char *path, enum vfs_type type,
                                 uint32_t mode) {
  char parent_path[VFS_MAX_PATH_SIZE];
  const char *name;
  size_t name_length;
  struct vfs_node *parent;
  struct vfs_node *node = NULL;
  int result;
  uint64_t flags;

  if (root == NULL ||
      !split_path(path, parent_path, sizeof(parent_path), &name, &name_length))
    return NULL;

  flags = spin_lock_irqsave(&vfs_lock);
  parent = vfs_lookup_unlocked(parent_path);
  if (parent == NULL || parent->type != VFS_DIR) {
    spin_unlock_irqrestore(&vfs_lock, flags);
    return NULL;
  }

  if (parent->mount_root != NULL)
    parent = parent->mount_root;
  if (parent->ops == NULL || parent->ops->create == NULL) {
    spin_unlock_irqrestore(&vfs_lock, flags);
    return NULL;
  }

  if (mode == 0)
    mode = type == VFS_DIR ? 0755 : 0644;

  result = parent->ops->create(parent, name, type, mode, &node);
  spin_unlock_irqrestore(&vfs_lock, flags);
  if (result < 0)
    return NULL;
  return node;
}

struct vfs_node *vfs_create(const char *path, enum vfs_type type) {
  return vfs_create_mode(path, type, type == VFS_DIR ? 0755 : 0644);
}

struct vfs_node *vfs_create_block(const char *path, struct block_device *device,
                                  uint64_t size) {
  struct vfs_node *node;

  if (device == NULL)
    return NULL;

  node = vfs_create_mode(path, VFS_BLOCK, 0660);
  if (node == NULL)
    return NULL;

  node->block = device;
  node->size = (size > SIZE_MAX) ? SIZE_MAX : (size_t)size;
  /*
   * A published block node inherits the device's write permission. Marking
   * every node read-only made /dev/sda unusable for fsck and mkfs, which
   * must repair a filesystem in place.
   */
  node->read_only = device->read_only;
  return node;
}

bool vfs_mount(const char *path, struct vfs_node *new_root) {
  struct vfs_node *node;
  struct vfs_mount *mount;
  uint64_t flags;

  if (new_root == NULL)
    return false;

  flags = spin_lock_irqsave(&vfs_lock);
  node = follow_mount(vfs_lookup_unlocked(path));
  if (node == NULL || node->type != VFS_DIR || node->mount_root != NULL) {
    spin_unlock_irqrestore(&vfs_lock, flags);
    return false;
  }

  mount = kmalloc(sizeof(*mount));
  if (mount == NULL) {
    spin_unlock_irqrestore(&vfs_lock, flags);
    return false;
  }

  mount->root = new_root;
  {
    size_t path_length = strlen(path);

    if (path_length >= sizeof(mount->path))
      path_length = sizeof(mount->path) - 1;
    memcpy(mount->path, path, path_length);
    mount->path[path_length] = '\0';
  }
  mount->next = mounts;
  mounts = mount;

  node->mount_root = new_root;
  new_root->parent = node;
  spin_unlock_irqrestore(&vfs_lock, flags);
  return true;
}

static size_t append_text(char *buffer, size_t size, size_t used,
                          const char *text) {
  size_t length = strlen(text);

  if (buffer != NULL && used < size) {
    size_t room = size - used - 1;

    if (length > room)
      length = room;
    memcpy(buffer + used, text, length);
  }
  return used + strlen(text);
}

size_t vfs_mounts_text(char *buffer, size_t size) {
  struct vfs_mount *mount;
  uint64_t flags;
  size_t used = 0;

  if (buffer != NULL && size > 0)
    buffer[0] = '\0';

  flags = spin_lock_irqsave(&vfs_lock);
  for (mount = mounts; mount != NULL; mount = mount->next) {
    const char *type = "unknown";
    const char *source = "none";
    const char *options = "rw";

    if (mount->root->ops != NULL && mount->root->ops->fs_type != NULL)
      type = mount->root->ops->fs_type;
    if (mount->root->block != NULL)
      source = mount->root->block->name;
    if (mount->root->read_only)
      options = "ro";
    used = append_text(buffer, size, used, source);
    used = append_text(buffer, size, used, " ");
    used = append_text(buffer, size, used, mount->path);
    used = append_text(buffer, size, used, " ");
    used = append_text(buffer, size, used, type);
    used = append_text(buffer, size, used, " ");
    used = append_text(buffer, size, used, options);
    used = append_text(buffer, size, used, " 0 0\n");
  }
  spin_unlock_irqrestore(&vfs_lock, flags);

  if (buffer != NULL && size > 0) {
    size_t end = used < size ? used : size - 1;

    buffer[end] = '\0';
  }
  return used;
}

int vfs_rename(const char *old_path, const char *new_path) {
  char old_parent_path[VFS_MAX_PATH_SIZE];
  char new_parent_path[VFS_MAX_PATH_SIZE];
  const char *old_name;
  const char *new_name;
  size_t old_name_length;
  size_t new_name_length;
  struct vfs_node *old_node;
  struct vfs_node *old_parent;
  struct vfs_node *new_parent;
  uint64_t flags;
  int result;

  if (old_path == NULL || new_path == NULL || old_path[0] != '/' ||
      new_path[0] != '/')
    return -EINVAL;
  if (!split_path(old_path, old_parent_path, sizeof(old_parent_path), &old_name,
                  &old_name_length) ||
      !split_path(new_path, new_parent_path, sizeof(new_parent_path), &new_name,
                  &new_name_length))
    return -EINVAL;
  (void)old_name_length;
  (void)new_name_length;

  flags = spin_lock_irqsave(&vfs_lock);
  if (vfs_lookup_node_unlocked(old_path, false, &old_node) < 0)
    old_node = NULL;
  if (vfs_lookup_node_unlocked(old_parent_path, true, &old_parent) < 0)
    old_parent = NULL;
  if (vfs_lookup_node_unlocked(new_parent_path, true, &new_parent) < 0)
    new_parent = NULL;
  if (old_node == NULL || old_parent == NULL || new_parent == NULL) {
    spin_unlock_irqrestore(&vfs_lock, flags);
    return -ENOENT;
  }
  if (old_node == root || old_node->mount_root != NULL) {
    spin_unlock_irqrestore(&vfs_lock, flags);
    return -EBUSY;
  }
  if (old_parent->mount_root != NULL)
    old_parent = old_parent->mount_root;
  if (new_parent->mount_root != NULL)
    new_parent = new_parent->mount_root;
  if (old_parent->type != VFS_DIR || new_parent->type != VFS_DIR) {
    spin_unlock_irqrestore(&vfs_lock, flags);
    return -ENOTDIR;
  }
  if (old_parent->ops != new_parent->ops) {
    spin_unlock_irqrestore(&vfs_lock, flags);
    return -EXDEV;
  }
  if (old_parent->ops == NULL || old_parent->ops->rename == NULL) {
    spin_unlock_irqrestore(&vfs_lock, flags);
    return -ENOSYS;
  }

  result = old_parent->ops->rename(old_parent, old_name, new_parent, new_name);
  spin_unlock_irqrestore(&vfs_lock, flags);
  return result;
}

int vfs_symlink(const char *target, const char *path) {
  char parent_path[VFS_MAX_PATH_SIZE];
  const char *name;
  size_t name_length;
  struct vfs_node *parent = NULL;
  uint64_t flags;
  int result;

  if (target == NULL || path == NULL || path[0] != '/')
    return -EINVAL;
  if (!split_path(path, parent_path, sizeof(parent_path), &name, &name_length))
    return -EINVAL;

  flags = spin_lock_irqsave(&vfs_lock);
  result = vfs_lookup_node_unlocked(parent_path, true, &parent);
  if (result < 0 || parent == NULL) {
    spin_unlock_irqrestore(&vfs_lock, flags);
    return result < 0 ? result : -ENOENT;
  }
  if (parent->mount_root != NULL)
    parent = parent->mount_root;
  if (parent->type != VFS_DIR) {
    spin_unlock_irqrestore(&vfs_lock, flags);
    return -ENOTDIR;
  }
  if (parent->read_only) {
    spin_unlock_irqrestore(&vfs_lock, flags);
    return -EROFS;
  }
  if (parent->ops == NULL || parent->ops->symlink == NULL) {
    spin_unlock_irqrestore(&vfs_lock, flags);
    return -EOPNOTSUPP;
  }

  result = parent->ops->symlink(parent, name, target);
  spin_unlock_irqrestore(&vfs_lock, flags);
  return result;
}

int vfs_readlink(const char *path, char *buffer, size_t size) {
  struct vfs_node *node = NULL;
  uint64_t flags;
  int result;

  if (path == NULL || buffer == NULL || size == 0)
    return -EINVAL;

  flags = spin_lock_irqsave(&vfs_lock);
  result = vfs_lookup_node_unlocked(path, false, &node);
  if (result < 0) {
    spin_unlock_irqrestore(&vfs_lock, flags);
    return result;
  }
  if (node == NULL || node->type != VFS_SYMLINK) {
    spin_unlock_irqrestore(&vfs_lock, flags);
    return -EINVAL;
  }
  result = vfs_readlink_node_unlocked(node, buffer, size);
  spin_unlock_irqrestore(&vfs_lock, flags);
  return result;
}

int vfs_sync(void) {
  struct vfs_mount *mount;
  int result = 0;

  if (!page_cache_kernel_sync())
    result = -EIO;

  for (mount = mounts; mount != NULL; mount = mount->next) {
    if (mount->root->ops == NULL || mount->root->ops->sync == NULL)
      continue;

    {
      int status = mount->root->ops->sync(mount->root);

      if (status < 0 && result == 0)
        result = status;
    }
  }

  return result;
}

enum vfs_type vfs_type_of(const struct vfs_node *node) {
  if (node == NULL)
    return 0;

  return node->type;
}

struct block_device *vfs_block_device(const struct vfs_node *node) {
  if (node == NULL)
    return NULL;

  return node->block;
}

int vfs_read(struct vfs_node *node, void *buffer, size_t size, size_t offset) {
  if (node == NULL)
    return -EINVAL;
  if (node->type == VFS_BLOCK)
    return block_read_bytes(node->block, offset, buffer, size);
  if (node->type != VFS_FILE)
    return -EISDIR;
  if (node->ops == NULL || node->ops->read == NULL)
    return -EIO;

  return node->ops->read(node, buffer, size, offset);
}

int vfs_write(struct vfs_node *node, const void *buffer, size_t size,
              size_t offset) {
  if (node == NULL)
    return -EINVAL;
  if (node->type == VFS_BLOCK)
    return block_write_bytes(node->block, offset, buffer, size);
  if (node->type != VFS_FILE)
    return -EISDIR;
  if (node->read_only)
    return -EROFS;
  if (node->ops == NULL || node->ops->write == NULL)
    return -EIO;

  return node->ops->write(node, buffer, size, offset);
}

int vfs_truncate(struct vfs_node *node, uint64_t size) {
  if (node == NULL)
    return -EINVAL;
  if (node->type == VFS_DIR)
    return -EISDIR;
  if (node->type != VFS_FILE)
    return -EINVAL;
  if (node->read_only)
    return -EROFS;
  if (node->ops == NULL || node->ops->truncate == NULL)
    return -ENOSYS;

  return node->ops->truncate(node, size);
}

void vfs_set_metadata(struct vfs_node *node, uint32_t mode, uint32_t uid,
                      uint32_t gid) {
  if (node == NULL)
    return;

  node->mode = mode & 07777;
  node->uid = uid;
  node->gid = gid;
}

bool vfs_access(const struct vfs_node *node, uint32_t uid, uint32_t gid,
                uint64_t caps, uint32_t flags) {
  uint32_t bits;

  if (node == NULL)
    return false;

  /*
   * Capability-based override. Root retains CAP_DAC_OVERRIDE by default, so
   * existing root behavior is preserved; a root process that dropped its
   * effective capability set is checked by mode bits like any other user.
   */
  if ((caps & ATTO_CAP_MASK_DAC_OVERRIDE) != 0)
    return true;
  if ((flags & (VFS_ACCESS_WRITE | VFS_ACCESS_EXEC)) == 0 &&
      (caps & ATTO_CAP_MASK_DAC_READ_SEARCH) != 0)
    return true;

  if (uid == node->uid)
    bits = (node->mode >> 6) & 7;
  else if (gid == node->gid)
    bits = (node->mode >> 3) & 7;
  else
    bits = node->mode & 7;

  return (bits & flags) == flags;
}

bool vfs_set_readonly_data(struct vfs_node *node, const void *data,
                           size_t size) {
  if (node == NULL || node->type != VFS_FILE)
    return false;

  node->data = (void *)data;
  node->size = size;
  node->read_only = true;
  return true;
}

bool vfs_stat(const char *path, struct atto_stat *result) {
  struct vfs_node *node;
  uint64_t flags;
  bool ok;

  if (result == NULL)
    return false;

  flags = spin_lock_irqsave(&vfs_lock);
  node = vfs_lookup_unlocked(path);
  if (node == NULL || node->ops == NULL || node->ops->stat == NULL) {
    spin_unlock_irqrestore(&vfs_lock, flags);
    return false;
  }
  ok = node->ops->stat(node, result);
  spin_unlock_irqrestore(&vfs_lock, flags);
  return ok;
}

bool vfs_lstat(const char *path, struct atto_stat *result) {
  struct vfs_node *node = NULL;
  uint64_t flags;
  bool ok;

  if (result == NULL)
    return false;

  flags = spin_lock_irqsave(&vfs_lock);
  if (vfs_lookup_node_unlocked(path, false, &node) < 0 || node == NULL ||
      node->ops == NULL || node->ops->stat == NULL) {
    spin_unlock_irqrestore(&vfs_lock, flags);
    return false;
  }
  ok = node->ops->stat(node, result);
  spin_unlock_irqrestore(&vfs_lock, flags);
  return ok;
}

int vfs_unlink(const char *path) {
  char parent_path[VFS_MAX_PATH_SIZE];
  const char *name;
  size_t name_length;
  struct vfs_node *node = NULL;
  struct vfs_node *parent = NULL;
  uint64_t flags;
  int result;

  if (path == NULL || path[0] != '/')
    return -EINVAL;

  if (!split_path(path, parent_path, sizeof(parent_path), &name, &name_length))
    return -EINVAL;

  flags = spin_lock_irqsave(&vfs_lock);
  result = vfs_lookup_node_unlocked(path, false, &node);
  if (result < 0) {
    spin_unlock_irqrestore(&vfs_lock, flags);
    return result;
  }
  if (node == root) {
    spin_unlock_irqrestore(&vfs_lock, flags);
    return -EPERM;
  }
  if (node->mount_root != NULL) {
    spin_unlock_irqrestore(&vfs_lock, flags);
    return -EBUSY;
  }
  if (node->read_only) {
    spin_unlock_irqrestore(&vfs_lock, flags);
    return -EROFS;
  }

  result = vfs_lookup_node_unlocked(parent_path, true, &parent);
  if (result < 0 || parent == NULL) {
    spin_unlock_irqrestore(&vfs_lock, flags);
    return result < 0 ? result : -ENOENT;
  }
  if (parent->mount_root != NULL)
    parent = parent->mount_root;
  if (parent->type != VFS_DIR) {
    spin_unlock_irqrestore(&vfs_lock, flags);
    return -ENOTDIR;
  }
  if (parent->ops == NULL || parent->ops->unlink == NULL) {
    spin_unlock_irqrestore(&vfs_lock, flags);
    return -EIO;
  }

  result = parent->ops->unlink(parent, name);
  spin_unlock_irqrestore(&vfs_lock, flags);
  return result;
}

const void *vfs_data(const struct vfs_node *node) {
  if (node == NULL)
    return NULL;

  return node->data;
}

size_t vfs_size(const struct vfs_node *node) {
  if (node == NULL)
    return 0;

  return node->size;
}
