/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/epoll.h>
#include <atto/eventfd.h>
#include <atto/file.h>
#include <atto/pipe.h>
#include <atto/slab.h>
#include <atto/socket.h>
#include <atto/syscall_abi.h>
#include <atto/timerfd.h>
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
  file->eventfd = NULL;
  file->timerfd = NULL;
  file->epoll = NULL;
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

struct file *file_alloc_eventfd(struct eventfd *efd, uint32_t flags) {
  struct file *file;

  if (efd == NULL)
    return NULL;
  file = file_alloc(FILE_EVENTFD, flags);
  if (file == NULL)
    return NULL;
  eventfd_ref(efd);
  file->eventfd = efd;
  return file;
}

struct file *file_alloc_timerfd(struct timerfd *tfd, uint32_t flags) {
  struct file *file;

  if (tfd == NULL)
    return NULL;
  file = file_alloc(FILE_TIMERFD, flags);
  if (file == NULL)
    return NULL;
  timerfd_ref(tfd);
  file->timerfd = tfd;
  return file;
}

struct file *file_alloc_epoll(struct epoll *ep) {
  struct file *file;

  if (ep == NULL)
    return NULL;
  file = file_alloc(FILE_EPOLL, FILE_READ);
  if (file == NULL)
    return NULL;
  epoll_ref(ep);
  file->epoll = ep;
  return file;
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
  if (file->type == FILE_EVENTFD && file->eventfd != NULL)
    eventfd_unref(file->eventfd);
  if (file->type == FILE_TIMERFD && file->timerfd != NULL)
    timerfd_unref(file->timerfd);
  if (file->type == FILE_EPOLL && file->epoll != NULL)
    epoll_unref(file->epoll);

  kfree(file);
}

short file_poll(struct file *file, short events) {
  short revents = 0;

  if (file == NULL)
    return LINUX_POLLNVAL;

  if (file->type == FILE_PIPE) {
    bool can_read = false;
    bool can_write = false;

    (void)pipe_poll(file->pipe, (events & LINUX_POLLIN) != 0,
                    (events & LINUX_POLLOUT) != 0, &can_read, &can_write);
    if (can_read)
      revents |= LINUX_POLLIN;
    if (can_write)
      revents |= LINUX_POLLOUT;
    if ((events & LINUX_POLLIN) != 0 && file->pipe != NULL &&
        file->pipe->writers == 0)
      revents |= LINUX_POLLHUP;
  } else if (file->type == FILE_SOCKET && file->socket != NULL) {
    uint32_t sock_revents = 0;

    (void)net_socket_poll(file->socket, (uint32_t)events, &sock_revents);
    revents |= (short)sock_revents;
  } else if (file->type == FILE_CONSOLE) {
    if ((events & LINUX_POLLOUT) != 0)
      revents |= LINUX_POLLOUT;
    /*
     * Console readability is not level-triggered in general; keep this
     * conservative so poll/select do not report spurious readable.
     */
  } else if (file->type == FILE_EVENTFD && file->eventfd != NULL) {
    revents = eventfd_poll(file->eventfd, events);
  } else if (file->type == FILE_TIMERFD && file->timerfd != NULL) {
    revents = timerfd_poll(file->timerfd, events);
  } else if (file->type == FILE_EPOLL && file->epoll != NULL) {
    /* epoll fd itself is not pollable in this minimal implementation. */
    (void)events;
  } else {
    if ((events & LINUX_POLLIN) != 0)
      revents |= LINUX_POLLIN;
    if ((events & LINUX_POLLOUT) != 0)
      revents |= LINUX_POLLOUT;
  }

  return revents;
}
