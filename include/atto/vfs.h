/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#pragma once

#include <atto/stat.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

struct block_device;
struct vfs_node;
struct vfs_ops;

#define VFS_NAME_SIZE 256

#define VFS_ACCESS_EXEC 1
#define VFS_ACCESS_WRITE 2
#define VFS_ACCESS_READ 4

#define VFS_SYMLOOP_MAX 8

enum vfs_type {
  VFS_DIR = 1,
  VFS_FILE = 2,
  VFS_BLOCK = 3,
  VFS_GPU = 4,
  VFS_SYMLINK = 5,
};

/**
 * Filesystem operations for a VFS node.
 *
 * The in-memory root filesystem provides the default implementation. A
 * mounted filesystem supplies its own table. Operations may be NULL when the
 * node type does not support them.
 */
struct vfs_ops {
  struct vfs_node *(*lookup)(struct vfs_node *dir, const char *name,
                             size_t length);
  int (*read)(struct vfs_node *node, void *buffer, size_t size, size_t offset);
  int (*write)(struct vfs_node *node, const void *buffer, size_t size,
               size_t offset);
  int (*create)(struct vfs_node *dir, const char *name, enum vfs_type type,
                uint32_t mode, struct vfs_node **result);
  int (*unlink)(struct vfs_node *dir, const char *name);
  int (*rename)(struct vfs_node *old_dir, const char *old_name,
                struct vfs_node *new_dir, const char *new_name);
  int (*truncate)(struct vfs_node *node, uint64_t size);
  bool (*stat)(struct vfs_node *node, struct atto_stat *result);
  int (*sync)(struct vfs_node *node);
  void (*destroy)(struct vfs_node *node);
  /**
   * Return entry \p index of a directory, or -ENOENT at the end.
   *
   * File systems with generated directories (procfs) fill \p name and
   * \p type instead of keeping a static child list. File systems with real
   * children leave this NULL.
   */
  int (*readdir)(struct vfs_node *dir, size_t index, char *name,
                 size_t name_size, enum vfs_type *type);
  /** Create a symbolic link named \p name in \p dir pointing to \p target. */
  int (*symlink)(struct vfs_node *dir, const char *name, const char *target);
  /** Read the target of a symbolic link node into \p buffer. */
  int (*readlink)(struct vfs_node *node, char *buffer, size_t size);
  /** Write a cached page back to storage. \p size is valid bytes in page. */
  int (*writepage)(struct vfs_node *node, uint64_t page_index, const void *data,
                   size_t size);
  /** Name printed in /proc/mounts, for example "ext2" or "proc". */
  const char *fs_type;
};

struct vfs_node {
  char name[VFS_NAME_SIZE];
  enum vfs_type type;
  size_t size;
  void *data;
  struct block_device *block;
  const struct vfs_ops *ops;
  void *private_data;
  struct vfs_node *parent;
  struct vfs_node *children;
  struct vfs_node *next;
  struct vfs_node *mount_root;
  bool read_only;
  uint32_t mode;
  uint32_t uid;
  uint32_t gid;
};

bool vfs_init(void);
struct vfs_node *vfs_root(void);

struct vfs_node *vfs_lookup(const char *path);
struct vfs_node *vfs_lookup_nofollow(const char *path);
struct vfs_node *vfs_create(const char *path, enum vfs_type type);
struct vfs_node *vfs_create_mode(const char *path, enum vfs_type type,
                                 uint32_t mode);
struct vfs_node *vfs_create_block(const char *path, struct block_device *device,
                                  uint64_t size);
enum vfs_type vfs_type_of(const struct vfs_node *node);
struct block_device *vfs_block_device(const struct vfs_node *node);

struct vfs_node *vfs_alloc_node(enum vfs_type type, const struct vfs_ops *ops,
                                void *private_data);
void vfs_free_node(struct vfs_node *node);

/** Mount a filesystem root on an existing directory node. */
bool vfs_mount(const char *path, struct vfs_node *new_root);

/**
 * Format the mount table for /proc/mounts.
 *
 * \returns the number of bytes that would be written, like snprintf.
 */
size_t vfs_mounts_text(char *buffer, size_t size);

/** Flush all mounted filesystems that provide a sync operation. */
int vfs_sync(void);

int vfs_read(struct vfs_node *node, void *buffer, size_t size, size_t offset);
int vfs_write(struct vfs_node *node, const void *buffer, size_t size,
              size_t offset);

bool vfs_set_readonly_data(struct vfs_node *node, const void *data,
                           size_t size);
void vfs_set_metadata(struct vfs_node *node, uint32_t mode, uint32_t uid,
                      uint32_t gid);
bool vfs_access(const struct vfs_node *node, uint32_t uid, uint32_t gid,
                uint64_t caps, uint32_t flags);
bool vfs_stat(const char *path, struct atto_stat *result);
bool vfs_lstat(const char *path, struct atto_stat *result);
int vfs_unlink(const char *path);
int vfs_rename(const char *old_path, const char *new_path);
int vfs_truncate(struct vfs_node *node, uint64_t size);
int vfs_symlink(const char *target, const char *path);
int vfs_readlink(const char *path, char *buffer, size_t size);
const void *vfs_data(const struct vfs_node *node);
size_t vfs_size(const struct vfs_node *node);
