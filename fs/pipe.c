/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/errno.h>
#include <atto/phys.h>
#include <atto/pipe.h>
#include <atto/slab.h>
#include <atto/wait.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define PIPE_SIZE ATTO_PAGE_SIZE

struct pipe *pipe_alloc(void) {
  struct pipe *pipe = kmalloc(sizeof(*pipe));
  uint64_t page;

  if (pipe == NULL)
    return NULL;

  page = phys_alloc_page();
  if (page == 0) {
    kfree(pipe);
    return NULL;
  }

  pipe->buffer = phys_to_virt(page);
  pipe->read_position = 0;
  pipe->write_position = 0;
  pipe->used = 0;
  pipe->readers = 0;
  pipe->writers = 0;
  spinlock_init(&pipe->lock, "pipe");
  wait_queue_init(&pipe->read_wait, "pipe-r");
  wait_queue_init(&pipe->write_wait, "pipe-w");
  return pipe;
}

void pipe_free(struct pipe *pipe) {
  if (pipe == NULL)
    return;

  if (pipe->buffer != NULL)
    phys_free_page(virt_to_phys(pipe->buffer));
  kfree(pipe);
}

int pipe_read(struct pipe *pipe, void *buffer, size_t count, bool nonblock) {
  uint8_t *destination = buffer;

  if (pipe == NULL || buffer == NULL)
    return -EINVAL;

  for (;;) {
    uint64_t flags = spin_lock_irqsave(&pipe->lock);

    if (pipe->used > 0) {
      size_t index;
      size_t n = count;

      if (n > pipe->used)
        n = pipe->used;
      for (index = 0; index < n; index++) {
        destination[index] = pipe->buffer[pipe->read_position];
        pipe->read_position = (pipe->read_position + 1) % PIPE_SIZE;
      }
      pipe->used -= n;
      spin_unlock_irqrestore(&pipe->lock, flags);
      wait_queue_wake_all(&pipe->write_wait);
      return (int)n;
    }

    if (pipe->writers == 0) {
      spin_unlock_irqrestore(&pipe->lock, flags);
      return 0;
    }

    spin_unlock_irqrestore(&pipe->lock, flags);
    if (nonblock)
      return -EAGAIN;
    {
      int wait_result = wait_queue_wait(&pipe->read_wait, true, 0);

      if (wait_result < 0)
        return wait_result;
    }
  }
}

int pipe_write(struct pipe *pipe, const void *buffer, size_t count,
               bool nonblock) {
  const uint8_t *source = buffer;

  if (pipe == NULL || buffer == NULL)
    return -EINVAL;

  for (;;) {
    uint64_t flags = spin_lock_irqsave(&pipe->lock);

    if (pipe->readers == 0) {
      spin_unlock_irqrestore(&pipe->lock, flags);
      return -EPIPE;
    }

    if (pipe->used < PIPE_SIZE) {
      size_t index;
      size_t n = count;

      if (n > PIPE_SIZE - pipe->used)
        n = PIPE_SIZE - pipe->used;
      for (index = 0; index < n; index++) {
        pipe->buffer[pipe->write_position] = source[index];
        pipe->write_position = (pipe->write_position + 1) % PIPE_SIZE;
      }
      pipe->used += n;
      spin_unlock_irqrestore(&pipe->lock, flags);
      wait_queue_wake_all(&pipe->read_wait);
      return (int)n;
    }

    spin_unlock_irqrestore(&pipe->lock, flags);
    if (nonblock)
      return -EAGAIN;
    {
      int wait_result = wait_queue_wait(&pipe->write_wait, true, 0);

      if (wait_result < 0)
        return wait_result;
    }
  }
}

int pipe_poll(struct pipe *pipe, bool want_read, bool want_write,
              bool *can_read, bool *can_write) {
  uint64_t flags;

  if (pipe == NULL)
    return -EINVAL;

  flags = spin_lock_irqsave(&pipe->lock);
  if (can_read != NULL)
    *can_read = want_read && (pipe->used > 0 || pipe->writers == 0);
  if (can_write != NULL)
    *can_write = want_write && (pipe->readers == 0 || pipe->used < PIPE_SIZE);
  spin_unlock_irqrestore(&pipe->lock, flags);
  return 0;
}
