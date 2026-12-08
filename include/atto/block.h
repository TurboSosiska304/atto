/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define BLOCK_SECTOR_SIZE 512
#define BLOCK_MAX_SECTOR_SIZE 4096

struct block_device;

struct block_ops {
  int (*read)(struct block_device *device, uint64_t lba, void *buffer,
              size_t count);
  int (*write)(struct block_device *device, uint64_t lba, const void *buffer,
               size_t count);
};

struct block_device {
  char name[16];
  uint64_t sectors;
  uint32_t sector_size;
  bool read_only;
  bool is_partition;
  uint64_t start_lba;
  struct block_device *parent;
  const struct block_ops *ops;
  void *private_data;
  struct block_device *next;
};

bool block_register(struct block_device *device);
bool block_unregister(struct block_device *device);
struct block_device *block_lookup(const char *name);
struct block_device *block_first(void);
struct block_device *block_next(const struct block_device *device);
uint32_t block_count(void);

int block_read(struct block_device *device, uint64_t lba, void *buffer,
               size_t count);
int block_write(struct block_device *device, uint64_t lba, const void *buffer,
                size_t count);

int block_read_bytes(struct block_device *device, uint64_t offset, void *buffer,
                     size_t size);
int block_write_bytes(struct block_device *device, uint64_t offset,
                      const void *buffer, size_t size);

/** Create /dev nodes for every registered block device. */
void block_publish_devices(void);

/** Print one line per registered block device. */
void block_print_devices(void);
