/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include "libc/atto.h"

#define ATTO_GPU_IOCTL_GET_INFO 0x6440
#define ATTO_GPU_IOCTL_CREATE_DUMB 0x6441
#define ATTO_GPU_IOCTL_MAP_DUMB 0x6442
#define ATTO_GPU_IOCTL_DESTROY_DUMB 0x6443
#define ATTO_GPU_IOCTL_SET_SCANOUT 0x6444
#define ATTO_GPU_IOCTL_PAGE_FLIP 0x6445
#define ATTO_GPU_IOCTL_CURSOR_SET 0x6446
#define ATTO_GPU_IOCTL_CURSOR_MOVE 0x6447

#define MAP_SHARED 0x01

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

static void put_u32(uint32_t value) {
  char buf[16];
  size_t n = 0;

  if (value == 0) {
    write(1, "0", 1);
    return;
  }
  while (value != 0 && n < sizeof(buf)) {
    buf[n++] = (char)('0' + (value % 10U));
    value /= 10U;
  }
  while (n > 0)
    write(1, &buf[--n], 1);
}

static void fail(const char *msg) {
  write(1, "kms: fail ", 10);
  write(1, msg, strlen(msg));
  write(1, "\n", 1);
  exit(1);
}

static void fill_pattern(uint32_t *pixels, uint32_t width, uint32_t height,
                         uint32_t pitch_pixels) {
  uint32_t x;
  uint32_t y;

  for (y = 0; y < height; y++) {
    for (x = 0; x < width; x++) {
      uint32_t color = 0x00101010U;

      if (x < 64 && y < 64)
        color = 0x00ff0000U; /* red */
      else if (x >= 64 && x < 128 && y < 64)
        color = 0x0000ff00U; /* green */
      else if (x >= 128 && x < 192 && y < 64)
        color = 0x000000ffU; /* blue */
      else if (x >= 192 && x < 256 && y < 64)
        color = 0x00ffffffU; /* white */
      else if (x >= 32 && x < 96 && y >= 96 && y < 160)
        color = 0x00ff8000U; /* orange marker */

      pixels[y * pitch_pixels + x] = color;
    }
  }
}

int main(int argc, char **argv, char **envp) {
  struct atto_gpu_info info;
  struct atto_gpu_create_dumb create;
  struct atto_gpu_map_dumb map;
  struct atto_gpu_scanout scanout;
  struct atto_gpu_handle flip;
  int fd;
  void *ptr;

  (void)argc;
  (void)argv;
  (void)envp;

  fd = open("/dev/dri/card0", O_RDWR, 0);
  if (fd < 0)
    fail("open");

  memset(&info, 0, sizeof(info));
  if (ioctl(fd, ATTO_GPU_IOCTL_GET_INFO, &info) < 0)
    fail("get_info");

  write(1, "kms: info ", 10);
  put_u32(info.width);
  write(1, "x", 1);
  put_u32(info.height);
  write(1, " pitch=", 7);
  put_u32(info.pitch);
  write(1, "\n", 1);

  memset(&create, 0, sizeof(create));
  create.width = info.width;
  create.height = info.height;
  create.bpp = 32;
  if (ioctl(fd, ATTO_GPU_IOCTL_CREATE_DUMB, &create) < 0)
    fail("create_dumb");

  write(1, "kms: dumb handle=", 17);
  put_u32(create.handle);
  write(1, " pitch=", 7);
  put_u32(create.pitch);
  write(1, " size=", 6);
  put_u32(create.size);
  write(1, "\n", 1);

  memset(&map, 0, sizeof(map));
  map.handle = create.handle;
  if (ioctl(fd, ATTO_GPU_IOCTL_MAP_DUMB, &map) < 0)
    fail("map_dumb");

  ptr = mmap(0, create.size, PROT_READ | PROT_WRITE, MAP_SHARED, fd,
             (long)map.offset);
  if (ptr == (void *)-1 || ptr == 0)
    fail("mmap");

  fill_pattern((uint32_t *)ptr, create.width, create.height, create.pitch / 4);

  memset(&scanout, 0, sizeof(scanout));
  scanout.handle = create.handle;
  scanout.width = create.width;
  scanout.height = create.height;
  if (ioctl(fd, ATTO_GPU_IOCTL_SET_SCANOUT, &scanout) < 0)
    fail("set_scanout");

  memset(&flip, 0, sizeof(flip));
  flip.handle = create.handle;
  if (ioctl(fd, ATTO_GPU_IOCTL_PAGE_FLIP, &flip) < 0)
    fail("page_flip");

  write(1, "kms: flip ok\n", 13);
  close(fd);
  return 0;
}
