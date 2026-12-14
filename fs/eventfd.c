/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/errno.h>
#include <atto/eventfd.h>
#include <atto/slab.h>
#include <atto/spinlock.h>
#include <atto/string.h>
#include <atto/syscall_abi.h>
#include <atto/wait.h>

struct eventfd *eventfd_alloc(uint32_t count, unsigned int flags) {
  struct eventfd *efd;

  efd = kmalloc(sizeof(*efd));
  if (efd == NULL)
    return NULL;
  memset(efd, 0, sizeof(*efd));
  efd->count = count;
  efd->flags = flags;
  efd->refs = 1;
  spinlock_init(&efd->lock, "eventfd");
  wait_queue_init(&efd->wait, "eventfd_wait");
  return efd;
}

void eventfd_ref(struct eventfd *efd) {
  uint64_t flags;

  if (efd == NULL)
    return;
  flags = spin_lock_irqsave(&efd->lock);
  efd->refs++;
  spin_unlock_irqrestore(&efd->lock, flags);
}

void eventfd_unref(struct eventfd *efd) {
  uint64_t flags;
  uint32_t refs;

  if (efd == NULL)
    return;
  flags = spin_lock_irqsave(&efd->lock);
  refs = --efd->refs;
  spin_unlock_irqrestore(&efd->lock, flags);
  if (refs == 0) {
    wait_queue_wake_all(&efd->wait);
    kfree(efd);
  }
}

short eventfd_poll(struct eventfd *efd, short events) {
  short revents = 0;
  uint64_t flags;
  uint64_t count;

  if (efd == NULL)
    return LINUX_POLLNVAL;
  flags = spin_lock_irqsave(&efd->lock);
  count = efd->count;
  spin_unlock_irqrestore(&efd->lock, flags);

  if ((events & LINUX_POLLIN) != 0 && count > 0)
    revents |= LINUX_POLLIN;
  if ((events & LINUX_POLLOUT) != 0 && count < 0xfffffffffffffffeULL)
    revents |= LINUX_POLLOUT;
  return revents;
}

int eventfd_read(struct eventfd *efd, void *buffer, size_t count,
                 bool nonblock) {
  uint64_t flags;
  uint64_t value;

  if (efd == NULL || buffer == NULL)
    return -EINVAL;
  if (count < sizeof(uint64_t))
    return -EINVAL;

  for (;;) {
    flags = spin_lock_irqsave(&efd->lock);
    if (efd->count > 0) {
      if ((efd->flags & LINUX_EFD_SEMAPHORE) != 0) {
        value = 1;
        efd->count--;
      } else {
        value = efd->count;
        efd->count = 0;
      }
      spin_unlock_irqrestore(&efd->lock, flags);
      memcpy(buffer, &value, sizeof(value));
      wait_queue_wake_all(&efd->wait);
      return (int)sizeof(value);
    }
    spin_unlock_irqrestore(&efd->lock, flags);
    if (nonblock)
      return -EAGAIN;
    {
      int r = wait_queue_wait(&efd->wait, true, 0);

      if (r == -EINTR)
        return -EINTR;
    }
  }
}

int eventfd_write(struct eventfd *efd, const void *buffer, size_t count,
                  bool nonblock) {
  uint64_t flags;
  uint64_t value;

  if (efd == NULL || buffer == NULL)
    return -EINVAL;
  if (count < sizeof(uint64_t))
    return -EINVAL;

  memcpy(&value, buffer, sizeof(value));
  if (value == 0xffffffffffffffffULL)
    return -EINVAL;

  for (;;) {
    flags = spin_lock_irqsave(&efd->lock);
    if (value > 0xfffffffffffffffeULL - efd->count) {
      spin_unlock_irqrestore(&efd->lock, flags);
      if (nonblock)
        return -EAGAIN;
      {
        int r = wait_queue_wait(&efd->wait, true, 0);

        if (r == -EINTR)
          return -EINTR;
      }
      continue;
    }
    efd->count += value;
    spin_unlock_irqrestore(&efd->lock, flags);
    wait_queue_wake_all(&efd->wait);
    return (int)sizeof(value);
  }
}
