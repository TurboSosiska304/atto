/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#pragma once

#include <stddef.h>
#include <stdint.h>

struct pipe {
  uint8_t *buffer;
  size_t read_position;
  size_t write_position;
  size_t used;
  uint32_t readers;
  uint32_t writers;
};

struct pipe *pipe_alloc(void);
void pipe_free(struct pipe *pipe);
int pipe_read(struct pipe *pipe, void *buffer, size_t count);
int pipe_write(struct pipe *pipe, const void *buffer, size_t count);
