/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/file.h>
#include <atto/pipe.h>
#include <atto/slab.h>
#include <atto/socket.h>
#include <atto/wait.h>

#include <stddef.h>
#include <stdint.h>

static struct file *file_alloc(enum file_type type, uint32_t flags) {
  struct file *file = kmalloc(sizeof(*file));

  if (file == NULL)
    return NULL;

  file->type = type;
  file->flags = flags;
  file->refs = 1;
  file->offset = 0;
  file->node = NULL;
  file->pipe = NULL;
  file->block = NULL;
  file->socket = NULL;
  file->nonblock = false;
  return file;
}

struct file *file_alloc_console(uint32_t flags) {
  return file_alloc(FILE_CONSOLE, flags);
}

struct file *file_alloc_vfs(struct vfs_node *node, uint32_t flags) {
  struct file *file = file_alloc(FILE_VFS, flags);

  if (file != NULL)
    file->node = node;
  return file;
}

struct file *file_alloc_pipe(struct pipe *pipe, uint32_t flags) {
  struct file *file;

  if (pipe == NULL)
    return NULL;

  file = file_alloc(FILE_PIPE, flags);
  if (file == NULL)
    return NULL;

  file->pipe = pipe;
  if ((flags & FILE_READ) != 0)
    pipe->readers++;
  if ((flags & FILE_WRITE) != 0)
    pipe->writers++;
  return file;
}

struct file *file_alloc_block(struct block_device *device, uint32_t flags) {
  struct file *file;

  if (device == NULL)
    return NULL;

  file = file_alloc(FILE_BLOCK, flags);
  if (file != NULL)
    file->block = device;
  return file;
}

struct file *file_alloc_socket(struct net_socket *socket, uint32_t flags) {
  struct file *file;

  if (socket == NULL)
    return NULL;

  file = file_alloc(FILE_SOCKET, flags);
  if (file != NULL)
    file->socket = socket;
  return file;
}

struct file *file_alloc_gpu(uint32_t flags) {
  return file_alloc(FILE_GPU, flags);
}

void file_ref(struct file *file) {
  if (file != NULL)
    file->refs++;
}

void file_unref(struct file *file) {
  if (file == NULL)
    return;
  if (--file->refs != 0)
    return;

  if (file->type == FILE_PIPE && file->pipe != NULL) {
    struct pipe *pipe = file->pipe;
    bool wake_read = false;
    bool wake_write = false;

    if ((file->flags & FILE_READ) != 0 && pipe->readers != 0) {
      pipe->readers--;
      if (pipe->readers == 0)
        wake_write = true;
    }
    if ((file->flags & FILE_WRITE) != 0 && pipe->writers != 0) {
      pipe->writers--;
      if (pipe->writers == 0)
        wake_read = true;
    }
    if (wake_read)
      wait_queue_wake_all(&pipe->read_wait);
    if (wake_write)
      wait_queue_wake_all(&pipe->write_wait);
    if (pipe->readers == 0 && pipe->writers == 0)
      pipe_free(pipe);
  }

  if (file->type == FILE_SOCKET && file->socket != NULL)
    net_socket_free(file->socket);

  kfree(file);
}
