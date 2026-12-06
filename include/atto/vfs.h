/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#pragma once

#include <stdbool.h>
#include <stddef.h>

enum vfs_type {
  VFS_DIR = 1,
  VFS_FILE = 2,
};

struct vfs_node;

bool vfs_init(void);
struct vfs_node *vfs_root(void);

struct vfs_node *vfs_lookup(const char *path);
struct vfs_node *vfs_create(const char *path, enum vfs_type type);

int vfs_read(struct vfs_node *node, void *buffer, size_t size, size_t offset);
int vfs_write(struct vfs_node *node, const void *buffer, size_t size,
              size_t offset);

bool vfs_set_readonly_data(struct vfs_node *node, const void *data, size_t size);
const void *vfs_data(const struct vfs_node *node);
size_t vfs_size(const struct vfs_node *node);
