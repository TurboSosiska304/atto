/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/errno.h>
#include <atto/phys.h>
#include <atto/pipe.h>
#include <atto/slab.h>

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
  return pipe;
}

void pipe_free(struct pipe *pipe) {
  if (pipe == NULL)
    return;

  if (pipe->buffer != NULL)
    phys_free_page(virt_to_phys(pipe->buffer));
  kfree(pipe);
}

int pipe_read(struct pipe *pipe, void *buffer, size_t count) {
  uint8_t *destination = buffer;
  size_t index;

  if (pipe == NULL || buffer == NULL)
    return -1;
  if (pipe->used == 0) {
    if (pipe->writers == 0)
      return 0;
    return -EAGAIN;
  }

  if (count > pipe->used)
    count = pipe->used;

  for (index = 0; index < count; index++) {
    destination[index] = pipe->buffer[pipe->read_position];
    pipe->read_position = (pipe->read_position + 1) % PIPE_SIZE;
  }

  pipe->used -= count;
  return (int)count;
}

int pipe_write(struct pipe *pipe, const void *buffer, size_t count) {
  const uint8_t *source = buffer;
  size_t index;

  if (pipe == NULL || buffer == NULL)
    return -1;
  if (pipe->readers == 0)
    return -EPIPE;
  if (pipe->used == PIPE_SIZE)
    return -EAGAIN;

  if (count > PIPE_SIZE - pipe->used)
    count = PIPE_SIZE - pipe->used;

  for (index = 0; index < count; index++) {
    pipe->buffer[pipe->write_position] = source[index];
    pipe->write_position = (pipe->write_position + 1) % PIPE_SIZE;
  }

  pipe->used += count;
  return (int)count;
}
