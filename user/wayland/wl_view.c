/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include "wl_client.h"

#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define PATH "/wlview.buf"

static uint32_t *pix;
static int W, H;

static int load_ppm(const char *name) {
  int fd = open(name, O_RDONLY);
  char hdr[128];
  ssize_t n;
  int maxv;
  char *p;
  char *end;
  size_t i = 0;
  size_t got = 0;
  uint8_t *rgb;
  if (fd < 0)
    return -1;
  /* read header bytes */
  while (got < sizeof(hdr) - 1) {
    n = read(fd, hdr + got, 1);
    if (n <= 0) {
      close(fd);
      return -1;
    }
    got += (size_t)n;
    hdr[got] = '\0';
    /* find start of pixel data: after "255\n" */
    if (got > 3 && hdr[got - 1] == '\n') {
      /* count newlines */
      int nl = 0;
      for (i = 0; i < got; i++)
        if (hdr[i] == '\n')
          nl++;
      if (nl >= 3)
        break;
    }
  }
  if (strncmp(hdr, "P6", 2) != 0) {
    close(fd);
    return -1;
  }
  p = hdr + 2;
  while (*p == ' ' || *p == '\n' || *p == '\r' || *p == '\t')
    p++;
  W = (int)strtol(p, &end, 10);
  p = end;
  while (*p == ' ' || *p == '\n' || *p == '\r' || *p == '\t')
    p++;
  H = (int)strtol(p, &end, 10);
  p = end;
  while (*p == ' ' || *p == '\n' || *p == '\r' || *p == '\t')
    p++;
  maxv = (int)strtol(p, &end, 10);
  p = end;
  if (*p == '\n')
    p++;
  if (W <= 0 || H <= 0 || maxv != 255) {
    close(fd);
    return -1;
  }
  rgb = (uint8_t *)malloc((size_t)W * (size_t)H * 3);
  pix = (uint32_t *)malloc((size_t)W * (size_t)H * 4);
  if (!rgb || !pix) {
    close(fd);
    return -1;
  }
  /* copy any pixel bytes already read after header */
  {
    size_t hdr_len = (size_t)(p - hdr);
    size_t extra = got > hdr_len ? got - hdr_len : 0;
    size_t need = (size_t)W * (size_t)H * 3;
    if (extra > need)
      extra = need;
    if (extra > 0)
      memcpy(rgb, hdr + hdr_len, extra);
    size_t off = extra;
    while (off < need) {
      n = read(fd, rgb + off, need - off);
      if (n <= 0)
        break;
      off += (size_t)n;
    }
  }
  close(fd);
  for (int y = 0; y < H; y++) {
    for (int x = 0; x < W; x++) {
      size_t o = ((size_t)y * (size_t)W + (size_t)x) * 3;
      pix[(size_t)y * (size_t)W + (size_t)x] = ((uint32_t)rgb[o] << 16) |
                                               ((uint32_t)rgb[o + 1] << 8) |
                                               (uint32_t)rgb[o + 2];
    }
  }
  free(rgb);
  return 0;
}

static void save(void) {
  int fd = open(PATH, O_WRONLY | O_CREAT | O_TRUNC, 0644);
  size_t off = 0;
  size_t len = (size_t)W * (size_t)H * 4;
  if (fd < 0)
    return;
  while (off < len) {
    ssize_t w = write(fd, (const uint8_t *)pix + off, len - off);
    if (w <= 0)
      break;
    off += (size_t)w;
  }
  close(fd);
}

int main(int argc, char **argv) {
  const char *img = argc > 1 ? argv[1] : "/share/sample.ppm";
  int fd;
  struct wl_msg m;
  if (load_ppm(img) < 0) {
    fprintf(stderr, "wl_view: load failed\n");
    return 1;
  }
  fd = wl_connect(5000);
  if (fd < 0) {
    fprintf(stderr, "wl_view: connect failed\n");
    return 1;
  }
  wl_msg_init(&m, WL_DISPLAY_ID, WL_DISPLAY_GET_REGISTRY);
  wl_msg_put_u32(&m, 2);
  wl_send(&m, fd);
  wl_msg_init(&m, 2, WL_REGISTRY_BIND);
  wl_msg_put_u32(&m, WL_NAME_COMPOSITOR);
  wl_msg_put_str(&m, "wl_compositor");
  wl_msg_put_u32(&m, 4);
  wl_msg_put_u32(&m, 3);
  wl_send(&m, fd);
  wl_msg_init(&m, 2, WL_REGISTRY_BIND);
  wl_msg_put_u32(&m, WL_NAME_SHM);
  wl_msg_put_str(&m, "wl_shm");
  wl_msg_put_u32(&m, 1);
  wl_msg_put_u32(&m, 4);
  wl_send(&m, fd);
  wl_msg_init(&m, 2, WL_REGISTRY_BIND);
  wl_msg_put_u32(&m, WL_NAME_XDG_WM_BASE);
  wl_msg_put_str(&m, "xdg_wm_base");
  wl_msg_put_u32(&m, 2);
  wl_msg_put_u32(&m, 6);
  wl_send(&m, fd);
  wl_msg_init(&m, 3, WL_COMPOSITOR_CREATE_SURFACE);
  wl_msg_put_u32(&m, 10);
  wl_send(&m, fd);
  wl_msg_init(&m, 6, XDG_WM_BASE_GET_XDG_SURFACE);
  wl_msg_put_u32(&m, 11);
  wl_msg_put_u32(&m, 10);
  wl_send(&m, fd);
  wl_msg_init(&m, 11, XDG_SURFACE_GET_TOPLEVEL);
  wl_msg_put_u32(&m, 12);
  wl_send(&m, fd);
  save();
  wl_msg_init(&m, 4, WL_SHM_CREATE_POOL);
  wl_msg_put_u32(&m, 30);
  wl_msg_put_str(&m, PATH);
  wl_msg_put_u32(&m, (uint32_t)((size_t)W * (size_t)H * 4));
  wl_send(&m, fd);
  wl_msg_init(&m, 30, WL_SHM_POOL_CREATE_BUFFER);
  wl_msg_put_u32(&m, 20);
  wl_msg_put_u32(&m, 0);
  wl_msg_put_i32(&m, W);
  wl_msg_put_i32(&m, H);
  wl_msg_put_i32(&m, W * 4);
  wl_msg_put_u32(&m, WL_SHM_FORMAT_XRGB8888);
  wl_send(&m, fd);
  wl_msg_init(&m, 10, WL_SURFACE_ATTACH);
  wl_msg_put_u32(&m, 20);
  wl_msg_put_i32(&m, 0);
  wl_msg_put_i32(&m, 0);
  wl_send(&m, fd);
  wl_msg_init(&m, 10, WL_SURFACE_COMMIT);
  wl_send(&m, fd);
  wl_flush(fd);
  printf("wl_view: ready\n");
  fflush(stdout);
  /* keep connection alive */
  for (;;) {
    char c;
    if (read(fd, &c, 1) <= 0)
      break;
  }
  close(fd);
  return 0;
}
