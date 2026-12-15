/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#pragma once

#include <stdbool.h>
#include <stdint.h>

struct vfs_node;
struct pipe;
struct block_device;
struct net_socket;
struct eventfd;
struct timerfd;
struct epoll;

#define FILE_READ 1
#define FILE_WRITE 2

enum file_type {
  FILE_CONSOLE = 1,
  FILE_VFS = 2,
  FILE_PIPE = 3,
  FILE_BLOCK = 4,
  FILE_SOCKET = 5,
  FILE_GPU = 6,
  FILE_EVENTFD = 7,
  FILE_TIMERFD = 8,
  FILE_EPOLL = 9,
};

struct file {
  enum file_type type;
  uint32_t flags;
  uint32_t refs;
  uint64_t offset;
  struct vfs_node *node;
  struct pipe *pipe;
  struct block_device *block;
  struct net_socket *socket;
  struct eventfd *eventfd;
  struct timerfd *timerfd;
  struct epoll *epoll;
  bool nonblock;
};

struct file *file_alloc_console(uint32_t flags);
struct file *file_alloc_vfs(struct vfs_node *node, uint32_t flags);
struct file *file_alloc_pipe(struct pipe *pipe, uint32_t flags);
struct file *file_alloc_block(struct block_device *device, uint32_t flags);
struct file *file_alloc_socket(struct net_socket *socket, uint32_t flags);
struct file *file_alloc_gpu(uint32_t flags);
struct file *file_alloc_eventfd(struct eventfd *efd, uint32_t flags);
struct file *file_alloc_timerfd(struct timerfd *tfd, uint32_t flags);
struct file *file_alloc_epoll(struct epoll *ep);
void file_ref(struct file *file);
void file_unref(struct file *file);
short file_poll(struct file *file, short events);
