/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/errno.h>
#include <atto/lapic.h>
#include <atto/sched.h>
#include <atto/slab.h>
#include <atto/spinlock.h>
#include <atto/string.h>
#include <atto/syscall_abi.h>
#include <atto/timerfd.h>
#include <atto/wait.h>

static uint64_t timerfd_ticks_from_ts(int64_t sec, int64_t nsec) {
  uint64_t ticks;
  uint64_t hz = (uint64_t)LAPIC_TIMER_HZ;

  if (sec < 0 || nsec < 0 || nsec >= 1000000000L)
    return (uint64_t)-1;
  ticks = (uint64_t)sec * hz;
  ticks +=
      ((uint64_t)nsec + (1000000000ULL / hz) - 1ULL) / (1000000000ULL / hz);
  return ticks;
}

static void timerfd_ts_from_ticks(uint64_t ticks, int64_t *sec, int64_t *nsec) {
  uint64_t hz = (uint64_t)LAPIC_TIMER_HZ;

  *sec = (int64_t)(ticks / hz);
  *nsec = (int64_t)((ticks % hz) * (1000000000ULL / hz));
}

static void timerfd_update_locked(struct timerfd *tfd, uint64_t now) {
  uint64_t delta;

  if (tfd == NULL || !tfd->armed || tfd->expirations != 0)
    return;
  if ((int64_t)(now - tfd->next_tick) < 0)
    return;

  if (tfd->interval_ticks == 0) {
    tfd->expirations = 1;
    tfd->armed = false;
    return;
  }

  delta = now - tfd->next_tick;
  tfd->expirations = 1 + delta / tfd->interval_ticks;
  tfd->next_tick += tfd->expirations * tfd->interval_ticks;
}

struct timerfd *timerfd_alloc(int clockid, unsigned int flags) {
  struct timerfd *tfd;

  if (clockid != LINUX_CLOCK_MONOTONIC && clockid != LINUX_CLOCK_REALTIME)
    return NULL;
  tfd = kmalloc(sizeof(*tfd));
  if (tfd == NULL)
    return NULL;
  memset(tfd, 0, sizeof(*tfd));
  tfd->clockid = clockid;
  tfd->flags = flags;
  tfd->refs = 1;
  spinlock_init(&tfd->lock, "timerfd");
  wait_queue_init(&tfd->wait, "timerfd_wait");
  return tfd;
}

void timerfd_ref(struct timerfd *tfd) {
  uint64_t flags;

  if (tfd == NULL)
    return;
  flags = spin_lock_irqsave(&tfd->lock);
  tfd->refs++;
  spin_unlock_irqrestore(&tfd->lock, flags);
}

void timerfd_unref(struct timerfd *tfd) {
  uint64_t flags;
  uint32_t refs;

  if (tfd == NULL)
    return;
  flags = spin_lock_irqsave(&tfd->lock);
  refs = --tfd->refs;
  spin_unlock_irqrestore(&tfd->lock, flags);
  if (refs == 0) {
    wait_queue_wake_all(&tfd->wait);
    kfree(tfd);
  }
}

int timerfd_settime(struct timerfd *tfd, int flags,
                    const struct timerfd_itimerspec *new_value,
                    struct timerfd_itimerspec *old_value) {
  uint64_t lock_flags;
  uint64_t now;
  uint64_t value_ticks;
  uint64_t interval_ticks;

  if (tfd == NULL || new_value == NULL)
    return -EINVAL;

  value_ticks = timerfd_ticks_from_ts(new_value->it_value.tv_sec,
                                      new_value->it_value.tv_nsec);
  interval_ticks = timerfd_ticks_from_ts(new_value->it_interval.tv_sec,
                                         new_value->it_interval.tv_nsec);
  if (value_ticks == (uint64_t)-1 || interval_ticks == (uint64_t)-1)
    return -EINVAL;

  now = sched_ticks();
  lock_flags = spin_lock_irqsave(&tfd->lock);
  timerfd_update_locked(tfd, now);
  if (old_value != NULL) {
    uint64_t remaining = 0;

    if (tfd->armed && tfd->expirations == 0 && tfd->next_tick > now)
      remaining = tfd->next_tick - now;
    timerfd_ts_from_ticks(remaining, &old_value->it_value.tv_sec,
                          &old_value->it_value.tv_nsec);
    timerfd_ts_from_ticks(tfd->interval_ticks, &old_value->it_interval.tv_sec,
                          &old_value->it_interval.tv_nsec);
  }

  tfd->interval_ticks = interval_ticks;
  tfd->expirations = 0;
  if (value_ticks == 0 && new_value->it_value.tv_sec == 0 &&
      new_value->it_value.tv_nsec == 0) {
    tfd->armed = false;
    tfd->next_tick = 0;
  } else {
    uint64_t base = now;

    if ((flags & LINUX_TFD_TIMER_ABSTIME) == 0) {
      if (value_ticks == 0)
        value_ticks = 1;
      tfd->next_tick = base + value_ticks;
    } else {
      tfd->next_tick = value_ticks;
    }
    tfd->armed = true;
    /* If absolute time already passed, make it immediately readable. */
    if ((flags & LINUX_TFD_TIMER_ABSTIME) != 0 &&
        (int64_t)(now - tfd->next_tick) >= 0) {
      tfd->expirations = 1;
      tfd->armed = interval_ticks != 0;
      if (tfd->armed)
        tfd->next_tick = now + interval_ticks;
    }
  }
  spin_unlock_irqrestore(&tfd->lock, lock_flags);
  wait_queue_wake_all(&tfd->wait);
  return 0;
}

int timerfd_gettime(struct timerfd *tfd,
                    struct timerfd_itimerspec *curr_value) {
  uint64_t flags;
  uint64_t now;
  uint64_t remaining = 0;

  if (tfd == NULL || curr_value == NULL)
    return -EINVAL;
  now = sched_ticks();
  flags = spin_lock_irqsave(&tfd->lock);
  timerfd_update_locked(tfd, now);
  if (tfd->armed && tfd->expirations == 0 && tfd->next_tick > now)
    remaining = tfd->next_tick - now;
  timerfd_ts_from_ticks(remaining, &curr_value->it_value.tv_sec,
                        &curr_value->it_value.tv_nsec);
  timerfd_ts_from_ticks(tfd->interval_ticks, &curr_value->it_interval.tv_sec,
                        &curr_value->it_interval.tv_nsec);
  spin_unlock_irqrestore(&tfd->lock, flags);
  return 0;
}

short timerfd_poll(struct timerfd *tfd, short events) {
  short revents = 0;
  uint64_t flags;
  uint64_t now;

  if (tfd == NULL)
    return LINUX_POLLNVAL;
  now = sched_ticks();
  flags = spin_lock_irqsave(&tfd->lock);
  timerfd_update_locked(tfd, now);
  if ((events & LINUX_POLLIN) != 0 && tfd->expirations > 0)
    revents |= LINUX_POLLIN;
  spin_unlock_irqrestore(&tfd->lock, flags);
  return revents;
}

int timerfd_read(struct timerfd *tfd, void *buffer, size_t count,
                 bool nonblock) {
  uint64_t flags;
  uint64_t now;
  uint64_t expirations;
  uint64_t next_tick;
  bool armed;

  if (tfd == NULL || buffer == NULL)
    return -EINVAL;
  if (count < sizeof(uint64_t))
    return -EINVAL;

  for (;;) {
    now = sched_ticks();
    flags = spin_lock_irqsave(&tfd->lock);
    timerfd_update_locked(tfd, now);
    if (tfd->expirations > 0) {
      expirations = tfd->expirations;
      tfd->expirations = 0;
      if (!tfd->armed)
        tfd->next_tick = 0;
      spin_unlock_irqrestore(&tfd->lock, flags);
      memcpy(buffer, &expirations, sizeof(expirations));
      return (int)sizeof(expirations);
    }
    armed = tfd->armed;
    next_tick = tfd->next_tick;
    spin_unlock_irqrestore(&tfd->lock, flags);

    if (nonblock)
      return -EAGAIN;
    if (!armed) {
      int r = wait_queue_wait(&tfd->wait, true, 0);

      if (r == -EINTR)
        return -EINTR;
      continue;
    }
    {
      int r = wait_queue_wait(&tfd->wait, true, next_tick);

      if (r == -EINTR)
        return -EINTR;
      /* timeout means timer likely expired; loop and recompute */
    }
  }
}
