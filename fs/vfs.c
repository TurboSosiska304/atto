/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/block.h>
#include <atto/errno.h>
#include <atto/slab.h>
#include <atto/string.h>
#include <atto/vfs.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define VFS_NAME_SIZE 32
#define VFS_MAX_FILE_SIZE 2048
#define VFS_MAX_PATH_SIZE 128

struct vfs_node {
  char name[VFS_NAME_SIZE];
  enum vfs_type type;
  size_t size;
  void *data;
  struct block_device *block;
  struct vfs_node *parent;
  struct vfs_node *children;
  struct vfs_node *next;
  bool read_only;
  uint32_t mode;
  uint32_t uid;
  uint32_t gid;
};

static struct vfs_node *root;

static struct vfs_node *find_child(struct vfs_node *parent, const char *name,
                                   size_t length) {
  struct vfs_node *child;

  if (parent == NULL || parent->type != VFS_DIR)
    return NULL;

  for (child = parent->children; child != NULL; child = child->next) {
    if (strlen(child->name) == length && memcmp(child->name, name, length) == 0)
      return child;
  }

  return NULL;
}

bool vfs_init(void) {
  root = kmalloc(sizeof(*root));
  if (root == NULL)
    return false;

  memset(root, 0, sizeof(*root));
  root->type = VFS_DIR;
  root->name[0] = '/';
  root->name[1] = '\0';
  root->mode = 0755;
  root->uid = 0;
  root->gid = 0;
  return true;
}

struct vfs_node *vfs_root(void) {
  return root;
}

struct vfs_node *vfs_lookup(const char *path) {
  struct vfs_node *node = root;
  const char *cursor = path;

  if (root == NULL || path == NULL)
    return NULL;

  while (*cursor == '/')
    cursor++;

  while (*cursor != '\0') {
    const char *start = cursor;
    size_t length = 0;

    while (cursor[length] != '\0' && cursor[length] != '/')
      length++;

    node = find_child(node, start, length);
    if (node == NULL)
      return NULL;

    cursor += length;
    while (*cursor == '/')
      cursor++;
  }

  return node;
}

struct vfs_node *vfs_create(const char *path, enum vfs_type type) {
  struct vfs_node *parent;
  struct vfs_node *node;
  const char *name;
  size_t name_length;
  size_t parent_length;

  if (root == NULL || path == NULL || path[0] != '/')
    return NULL;

  name = path + strlen(path);
  while (name > path && name[-1] != '/')
    name--;

  name_length = strlen(name);
  if (name_length == 0 || name_length >= VFS_NAME_SIZE)
    return NULL;

  parent_length = (size_t)(name - path);
  if (parent_length == 0 || parent_length >= VFS_MAX_PATH_SIZE)
    return NULL;

  {
    char parent_path[VFS_MAX_PATH_SIZE];

    memcpy(parent_path, path, parent_length);
    parent_path[parent_length] = '\0';
    parent = vfs_lookup(parent_path);
  }

  if (parent == NULL || parent->type != VFS_DIR)
    return NULL;

  if (find_child(parent, name, name_length) != NULL)
    return NULL;

  node = kmalloc(sizeof(*node));
  if (node == NULL)
    return NULL;

  memset(node, 0, sizeof(*node));
  memcpy(node->name, name, name_length);
  node->name[name_length] = '\0';
  node->type = type;
  node->mode = type == VFS_DIR ? 0755 : 0644;
  node->uid = 0;
  node->gid = 0;
  node->parent = parent;
  node->next = parent->children;
  parent->children = node;

  return node;
}

struct vfs_node *vfs_create_block(const char *path, struct block_device *device,
                                  uint64_t size) {
  struct vfs_node *node;

  if (device == NULL)
    return NULL;

  node = vfs_create(path, VFS_BLOCK);
  if (node == NULL)
    return NULL;

  node->block = device;
  node->size = (size > SIZE_MAX) ? SIZE_MAX : (size_t)size;
  node->read_only = true;
  node->mode = 0660;
  return node;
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
  size_t available;

  if (node == NULL)
    return -EINVAL;
  if (node->type == VFS_BLOCK)
    return block_read_bytes(node->block, offset, buffer, size);
  if (node->type != VFS_FILE)
    return -EISDIR;
  if (size == 0 || offset >= node->size)
    return 0;

  available = node->size - offset;
  if (size > available)
    size = available;

  memcpy(buffer, (const uint8_t *)node->data + offset, size);
  return (int)size;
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
                uint32_t flags) {
  uint32_t bits;

  if (node == NULL)
    return false;
  if (uid == 0)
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
  const struct vfs_node *node;

  if (result == NULL)
    return false;

  node = vfs_lookup(path);
  if (node == NULL)
    return false;

  result->size = node->size;
  result->mode = node->mode;
  result->uid = node->uid;
  result->gid = node->gid;
  result->type =
      node->type == VFS_DIR
          ? ATTO_STAT_DIR
          : (node->type == VFS_BLOCK ? ATTO_STAT_BLOCK : ATTO_STAT_FILE);
  result->pad = 0;
  return true;
}

int vfs_unlink(const char *path) {
  struct vfs_node *node;
  struct vfs_node **link;

  if (path == NULL || path[0] != '/')
    return -EINVAL;

  node = vfs_lookup(path);
  if (node == NULL)
    return -ENOENT;
  if (node == root)
    return -EPERM;
  if (node->read_only)
    return -EROFS;
  if (node->type == VFS_DIR && node->children != NULL)
    return -ENOTEMPTY;

  link = &node->parent->children;
  while (*link != NULL && *link != node)
    link = &(*link)->next;
  if (*link != node)
    return -ENOENT;
  *link = node->next;

  if (node->data != NULL)
    kfree(node->data);
  kfree(node);
  return 0;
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

int vfs_write(struct vfs_node *node, const void *buffer, size_t size,
              size_t offset) {
  size_t new_size;

  if (node == NULL)
    return -EINVAL;
  if (node->type == VFS_BLOCK)
    return block_write_bytes(node->block, offset, buffer, size);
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
