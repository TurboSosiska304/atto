/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#pragma once

#include <atto/wait.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

struct eventfd {
  uint64_t count;
  unsigned int flags;
  uint32_t refs;
  struct spinlock lock;
  struct wait_queue wait;
};

struct eventfd *eventfd_alloc(uint32_t count, unsigned int flags);
void eventfd_ref(struct eventfd *efd);
void eventfd_unref(struct eventfd *efd);
int eventfd_read(struct eventfd *efd, void *buffer, size_t count,
                 bool nonblock);
int eventfd_write(struct eventfd *efd, const void *buffer, size_t count,
                  bool nonblock);
short eventfd_poll(struct eventfd *efd, short events);
