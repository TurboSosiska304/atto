/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

struct atto_gpu_info {
  uint32_t width;
  uint32_t height;
  uint32_t pitch;
  uint32_t bpp;
  uint32_t format;
  uint32_t reserved[3];
};

struct atto_gpu_create_dumb {
  uint32_t width;
  uint32_t height;
  uint32_t bpp;
  uint32_t handle;
  uint32_t pitch;
  uint32_t size;
};

struct atto_gpu_map_dumb {
  uint32_t handle;
  uint32_t reserved;
  uint64_t offset;
};

struct atto_gpu_handle {
  uint32_t handle;
  uint32_t reserved;
};

struct atto_gpu_scanout {
  uint32_t handle;
  uint32_t x;
  uint32_t y;
  uint32_t width;
  uint32_t height;
};

struct atto_gpu_cursor {
  uint32_t handle;
  int32_t x;
  int32_t y;
  uint32_t hot_x;
  uint32_t hot_y;
};

/*
 * atto virtio-gpu KMS ioctls. These are intentionally small and DRM-like in
 * shape, not binary-compatible with Linux DRM. The mmap offset for a dumb
 * buffer is the value returned by ATTO_GPU_MAP_DUMB (handle * page size).
 */
#define ATTO_GPU_IOCTL_GET_INFO 0x6440
#define ATTO_GPU_IOCTL_CREATE_DUMB 0x6441
#define ATTO_GPU_IOCTL_MAP_DUMB 0x6442
#define ATTO_GPU_IOCTL_DESTROY_DUMB 0x6443
#define ATTO_GPU_IOCTL_SET_SCANOUT 0x6444
#define ATTO_GPU_IOCTL_PAGE_FLIP 0x6445
#define ATTO_GPU_IOCTL_CURSOR_SET 0x6446
#define ATTO_GPU_IOCTL_CURSOR_MOVE 0x6447

#define ATTO_GPU_FORMAT_B8G8R8X8 1
#define ATTO_GPU_FORMAT_B8G8R8A8 2

/**
 * Probe and initialize a virtio-gpu PCI device.
 *
 * Brings up one scanout, draws a test pattern, and programs a hardware cursor.
 * When no boot framebuffer console is active, the scanout is registered as the
 * kernel framebuffer console.
 *
 * \returns true when a device was initialized
 */
bool virtio_gpu_init(void);

bool virtio_gpu_available(void);
int virtio_gpu_ioctl(uint64_t req, void *arg);
int virtio_gpu_mmap(uint64_t offset, uint64_t length, uint64_t *phys_out);
uint32_t virtio_gpu_width(void);
uint32_t virtio_gpu_height(void);
uint32_t virtio_gpu_pitch(void);
