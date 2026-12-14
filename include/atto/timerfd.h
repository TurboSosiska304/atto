/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#pragma once

#include <atto/wait.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

struct timerfd {
  int clockid;
  unsigned int flags;
  bool armed;
  uint64_t interval_ticks;
  uint64_t next_tick;
  uint64_t expirations;
  uint32_t refs;
  struct spinlock lock;
  struct wait_queue wait;
};

struct timerfd_itimerspec {
  struct {
    int64_t tv_sec;
    int64_t tv_nsec;
  } it_interval;
  struct {
    int64_t tv_sec;
    int64_t tv_nsec;
  } it_value;
};

struct timerfd *timerfd_alloc(int clockid, unsigned int flags);
void timerfd_ref(struct timerfd *tfd);
void timerfd_unref(struct timerfd *tfd);
int timerfd_settime(struct timerfd *tfd, int flags,
                    const struct timerfd_itimerspec *new_value,
                    struct timerfd_itimerspec *old_value);
int timerfd_gettime(struct timerfd *tfd, struct timerfd_itimerspec *curr_value);
int timerfd_read(struct timerfd *tfd, void *buffer, size_t count,
                 bool nonblock);
short timerfd_poll(struct timerfd *tfd, short events);
