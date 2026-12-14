/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#pragma once

#include <atto/file.h>
#include <atto/spinlock.h>
#include <atto/syscall_abi.h>
#include <atto/wait.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define EPOLL_MAX_WATCHES 32

struct epoll_watch {
  bool used;
  int fd;
  uint32_t events;
  uint64_t data;
  struct file *file;
};

struct epoll {
  struct epoll_watch watches[EPOLL_MAX_WATCHES];
  uint32_t refs;
  struct spinlock lock;
  struct wait_queue wait;
};

struct epoll *epoll_alloc(void);
void epoll_ref(struct epoll *ep);
void epoll_unref(struct epoll *ep);
int epoll_ctl(struct epoll *ep, int op, int fd, struct file *file,
              const struct linux_epoll_event *event);
int epoll_wait_collect(struct epoll *ep, struct linux_epoll_event *events,
                       int maxevents, short (*poll_fn)(struct file *, short));
