/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/epoll.h>
#include <atto/errno.h>
#include <atto/file.h>
#include <atto/slab.h>
#include <atto/spinlock.h>
#include <atto/string.h>
#include <atto/syscall_abi.h>
#include <atto/wait.h>

struct epoll *epoll_alloc(void) {
  struct epoll *ep;

  ep = kmalloc(sizeof(*ep));
  if (ep == NULL)
    return NULL;
  memset(ep, 0, sizeof(*ep));
  ep->refs = 1;
  spinlock_init(&ep->lock, "epoll");
  wait_queue_init(&ep->wait, "epoll_wait");
  return ep;
}

void epoll_ref(struct epoll *ep) {
  uint64_t flags;

  if (ep == NULL)
    return;
  flags = spin_lock_irqsave(&ep->lock);
  ep->refs++;
  spin_unlock_irqrestore(&ep->lock, flags);
}

void epoll_unref(struct epoll *ep) {
  uint64_t flags;
  uint32_t refs;
  struct file *files[EPOLL_MAX_WATCHES];
  size_t count = 0;
  size_t i;

  if (ep == NULL)
    return;
  flags = spin_lock_irqsave(&ep->lock);
  refs = --ep->refs;
  if (refs == 0) {
    for (i = 0; i < EPOLL_MAX_WATCHES; i++) {
      if (ep->watches[i].used && ep->watches[i].file != NULL) {
        files[count++] = ep->watches[i].file;
        ep->watches[i].file = NULL;
        ep->watches[i].used = false;
      }
    }
  }
  spin_unlock_irqrestore(&ep->lock, flags);
  if (refs != 0)
    return;

  for (i = 0; i < count; i++)
    file_unref(files[i]);
  wait_queue_wake_all(&ep->wait);
  kfree(ep);
}

static struct epoll_watch *epoll_find_locked(struct epoll *ep, int fd) {
  size_t i;

  for (i = 0; i < EPOLL_MAX_WATCHES; i++) {
    if (ep->watches[i].used && ep->watches[i].fd == fd)
      return &ep->watches[i];
  }
  return NULL;
}

int epoll_ctl(struct epoll *ep, int op, int fd, struct file *file,
              const struct linux_epoll_event *event) {
  uint64_t flags;
  struct epoll_watch *watch;
  size_t i;

  if (ep == NULL || file == NULL)
    return -EINVAL;
  if (op != LINUX_EPOLL_CTL_DEL && event == NULL)
    return -EINVAL;
  if (op != LINUX_EPOLL_CTL_DEL && event != NULL) {
    if ((event->events & (LINUX_EPOLLET | LINUX_EPOLLONESHOT)) != 0)
      return -EINVAL;
  }

  flags = spin_lock_irqsave(&ep->lock);
  watch = epoll_find_locked(ep, fd);

  if (op == LINUX_EPOLL_CTL_ADD) {
    if (watch != NULL) {
      spin_unlock_irqrestore(&ep->lock, flags);
      return -EEXIST;
    }
    for (i = 0; i < EPOLL_MAX_WATCHES; i++) {
      if (!ep->watches[i].used) {
        ep->watches[i].used = true;
        ep->watches[i].fd = fd;
        ep->watches[i].events = event->events;
        ep->watches[i].data = event->data;
        ep->watches[i].file = file;
        file_ref(file);
        spin_unlock_irqrestore(&ep->lock, flags);
        wait_queue_wake_all(&ep->wait);
        return 0;
      }
    }
    spin_unlock_irqrestore(&ep->lock, flags);
    return -ENOMEM;
  }

  if (op == LINUX_EPOLL_CTL_MOD) {
    if (watch == NULL) {
      spin_unlock_irqrestore(&ep->lock, flags);
      return -ENOENT;
    }
    watch->events = event->events;
    watch->data = event->data;
    if (watch->file != file) {
      struct file *old = watch->file;

      watch->file = file;
      file_ref(file);
      spin_unlock_irqrestore(&ep->lock, flags);
      file_unref(old);
      wait_queue_wake_all(&ep->wait);
      return 0;
    }
    spin_unlock_irqrestore(&ep->lock, flags);
    wait_queue_wake_all(&ep->wait);
    return 0;
  }

  if (op == LINUX_EPOLL_CTL_DEL) {
    struct file *old;

    if (watch == NULL) {
      spin_unlock_irqrestore(&ep->lock, flags);
      return -ENOENT;
    }
    old = watch->file;
    watch->used = false;
    watch->file = NULL;
    watch->fd = -1;
    watch->events = 0;
    watch->data = 0;
    spin_unlock_irqrestore(&ep->lock, flags);
    file_unref(old);
    wait_queue_wake_all(&ep->wait);
    return 0;
  }

  spin_unlock_irqrestore(&ep->lock, flags);
  return -EINVAL;
}

int epoll_wait_collect(struct epoll *ep, struct linux_epoll_event *events,
                       int maxevents, short (*poll_fn)(struct file *, short)) {
  uint64_t flags;
  int count = 0;
  size_t i;

  if (ep == NULL || events == NULL || poll_fn == NULL || maxevents <= 0)
    return -EINVAL;

  /*
   * Snapshot under lock, then poll outside lock. Files are ref'd while
   * stored in watches; we also ref during snapshot for safety.
   */
  struct {
    struct file *file;
    uint32_t events;
    uint64_t data;
  } snap[EPOLL_MAX_WATCHES];
  size_t snap_count = 0;

  flags = spin_lock_irqsave(&ep->lock);
  for (i = 0; i < EPOLL_MAX_WATCHES && snap_count < EPOLL_MAX_WATCHES; i++) {
    if (!ep->watches[i].used || ep->watches[i].file == NULL)
      continue;
    snap[snap_count].file = ep->watches[i].file;
    snap[snap_count].events = ep->watches[i].events;
    snap[snap_count].data = ep->watches[i].data;
    file_ref(snap[snap_count].file);
    snap_count++;
  }
  spin_unlock_irqrestore(&ep->lock, flags);

  for (i = 0; i < snap_count && count < maxevents; i++) {
    short revents = poll_fn(snap[i].file, (short)snap[i].events);

    if (revents != 0) {
      events[count].events = (uint32_t)revents &
                             (snap[i].events | LINUX_EPOLLERR | LINUX_EPOLLHUP);
      events[count].data = snap[i].data;
      count++;
    }
    file_unref(snap[i].file);
  }
  for (; i < snap_count; i++)
    file_unref(snap[i].file);

  return count;
}
