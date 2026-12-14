/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/block.h>
#include <atto/errno.h>
#include <atto/printk.h>
#include <atto/string.h>
#include <atto/trace.h>
#include <atto/vfs.h>

#include <limits.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

static struct block_device *devices;
static uint32_t device_total;

static uint64_t device_bytes(const struct block_device *device) {
  if (device->sector_size == 0)
    return 0;
  if (device->sectors > UINT64_MAX / device->sector_size)
    return UINT64_MAX;
  return device->sectors * device->sector_size;
}

static bool device_bounds(const struct block_device *device, uint64_t offset,
                          size_t size) {
  uint64_t total = device_bytes(device);

  return offset <= total && size <= total - offset;
}

bool block_register(struct block_device *device) {
  struct block_device *cursor;

  if (device == NULL || device->name[0] == '\0' || device->ops == NULL ||
      device->sector_size == 0 || device->sectors == 0)
    return false;
  if (device->sector_size > BLOCK_MAX_SECTOR_SIZE)
    return false;
  if (device->sectors > UINT64_MAX / device->sector_size)
    return false;

  for (cursor = devices; cursor != NULL; cursor = cursor->next) {
    if (strcmp(cursor->name, device->name) == 0)
      return false;
  }

  device->next = devices;
  devices = device;
  device_total++;
  return true;
}

bool block_unregister(struct block_device *device) {
  struct block_device *cursor;
  struct block_device *prev = NULL;

  if (device == NULL)
    return false;

  for (cursor = devices; cursor != NULL; prev = cursor, cursor = cursor->next) {
    if (cursor != device)
      continue;
    if (prev == NULL)
      devices = cursor->next;
    else
      prev->next = cursor->next;
    cursor->next = NULL;
    if (device_total > 0)
      device_total--;
    return true;
  }

  return false;
}

struct block_device *block_lookup(const char *name) {
  struct block_device *device;

  if (name == NULL)
    return NULL;

  for (device = devices; device != NULL; device = device->next) {
    if (strcmp(device->name, name) == 0)
      return device;
  }

  return NULL;
}

struct block_device *block_first(void) {
  return devices;
}

struct block_device *block_next(const struct block_device *device) {
  if (device == NULL)
    return devices;

  return device->next;
}

uint32_t block_count(void) {
  return device_total;
}

int block_read(struct block_device *device, uint64_t lba, void *buffer,
               size_t count) {
  int r;
  if (device == NULL || buffer == NULL || device->ops == NULL ||
      device->ops->read == NULL)
    return -EINVAL;
  if (count == 0)
    return 0;
  if (lba > device->sectors || (uint64_t)count > device->sectors - lba)
    return -EIO;

  r = device->ops->read(device, lba, buffer, count);
  trace_point(TRACE_BLOCK_IO, 1, lba, (uint64_t)count);
  return r;
}

int block_write(struct block_device *device, uint64_t lba, const void *buffer,
                size_t count) {
  int r;
  if (device == NULL || buffer == NULL || device->ops == NULL ||
      device->ops->write == NULL)
    return -EINVAL;
  if (device->read_only)
    return -EROFS;
  if (count == 0)
    return 0;
  if (lba > device->sectors || (uint64_t)count > device->sectors - lba)
    return -EIO;

  r = device->ops->write(device, lba, buffer, count);
  trace_point(TRACE_BLOCK_IO, 2, lba, (uint64_t)count);
  return r;
}

int block_read_bytes(struct block_device *device, uint64_t offset, void *buffer,
                     size_t size) {
  uint8_t bounce[BLOCK_MAX_SECTOR_SIZE];
  size_t done = 0;

  if (device == NULL || buffer == NULL)
    return -EINVAL;
  if (device->sector_size == 0 || device->sector_size > BLOCK_MAX_SECTOR_SIZE)
    return -EIO;
  if (size > (size_t)INT_MAX)
    return -EINVAL;
  if (!device_bounds(device, offset, size))
    return -EIO;

  while (done < size) {
    uint64_t position = offset + done;
    uint64_t sector = position / device->sector_size;
    size_t within = (size_t)(position % device->sector_size);
    size_t chunk = device->sector_size - within;
    int result;

    if (chunk > size - done)
      chunk = size - done;

    result = block_read(device, sector, bounce, 1);
    if (result < 0)
      return result;

    memcpy((uint8_t *)buffer + done, bounce + within, chunk);
    done += chunk;
  }

  return (int)size;
}

int block_write_bytes(struct block_device *device, uint64_t offset,
                      const void *buffer, size_t size) {
  uint8_t bounce[BLOCK_MAX_SECTOR_SIZE];
  size_t done = 0;

  if (device == NULL || buffer == NULL)
    return -EINVAL;
  if (device->sector_size == 0 || device->sector_size > BLOCK_MAX_SECTOR_SIZE)
    return -EIO;
  if (size > (size_t)INT_MAX)
    return -EINVAL;
  if (!device_bounds(device, offset, size))
    return -EIO;

  while (done < size) {
    uint64_t position = offset + done;
    uint64_t sector = position / device->sector_size;
    size_t within = (size_t)(position % device->sector_size);
    size_t chunk = device->sector_size - within;
    int result;

    if (chunk > size - done)
      chunk = size - done;

    if (within == 0 && chunk == device->sector_size) {
      result = block_write(device, sector, (const uint8_t *)buffer + done, 1);
    } else {
      result = block_read(device, sector, bounce, 1);
      if (result < 0)
        return result;
      memcpy(bounce + within, (const uint8_t *)buffer + done, chunk);
      result = block_write(device, sector, bounce, 1);
    }

    if (result < 0)
      return result;
    done += chunk;
  }

  return (int)size;
}

void block_publish_devices(void) {
  struct block_device *device;

  if (vfs_lookup("/dev") == NULL)
    (void)vfs_create("/dev", VFS_DIR);

  for (device = devices; device != NULL; device = device->next) {
    char path[32];
    size_t length = strlen(device->name);

    if (length + 6 > sizeof(path))
      continue;

    memcpy(path, "/dev/", 5);
    memcpy(path + 5, device->name, length + 1);
    (void)vfs_create_block(path, device, device_bytes(device));
  }
}

void block_print_devices(void) {
  struct block_device *device;

  for (device = devices; device != NULL; device = device->next) {
    printk("atto: block %s sectors=%u size=%u MiB\n", device->name,
           (unsigned int)device->sectors,
           (unsigned int)(device_bytes(device) >> 20));
  }
}
