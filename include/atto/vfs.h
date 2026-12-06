/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#pragma once

#include <atto/stat.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

struct block_device;

enum vfs_type {
  VFS_DIR = 1,
  VFS_FILE = 2,
  VFS_BLOCK = 3,
};

struct vfs_node;

#define VFS_ACCESS_EXEC 1
#define VFS_ACCESS_WRITE 2
#define VFS_ACCESS_READ 4

bool vfs_init(void);
struct vfs_node *vfs_root(void);

struct vfs_node *vfs_lookup(const char *path);
struct vfs_node *vfs_create(const char *path, enum vfs_type type);
struct vfs_node *vfs_create_block(const char *path, struct block_device *device,
                                  uint64_t size);
enum vfs_type vfs_type_of(const struct vfs_node *node);
struct block_device *vfs_block_device(const struct vfs_node *node);

int vfs_read(struct vfs_node *node, void *buffer, size_t size, size_t offset);
int vfs_write(struct vfs_node *node, const void *buffer, size_t size,
              size_t offset);

bool vfs_set_readonly_data(struct vfs_node *node, const void *data,
                           size_t size);
void vfs_set_metadata(struct vfs_node *node, uint32_t mode, uint32_t uid,
                      uint32_t gid);
bool vfs_access(const struct vfs_node *node, uint32_t uid, uint32_t gid,
                uint32_t flags);
bool vfs_stat(const char *path, struct atto_stat *result);
int vfs_unlink(const char *path);
const void *vfs_data(const struct vfs_node *node);
size_t vfs_size(const struct vfs_node *node);
