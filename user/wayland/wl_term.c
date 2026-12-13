/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include "font8x8.h"
#include "wl_client.h"

#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <sys/stat.h>
#include <unistd.h>

#define W 160
#define H 100
#define PATH "/wlterm.buf"

static uint32_t pix[W * H];
static char line[64];
static size_t line_len;

static void draw(void) {
  int x, y;
  const char *prompt = "atto$ ";
  for (y = 0; y < H; y++)
    for (x = 0; x < W; x++)
      pix[y * W + x] = 0x00101018U;
  /* title */
  {
    const char *t = "atto term";
    int cx = 8;
    while (*t) {
      int r, c;
      uint8_t ch = (uint8_t)*t;
      for (r = 0; r < 8; r++)
        for (c = 0; c < 8; c++) {
          uint32_t col = (atto_wl_font8x8[ch][r] & (0x80U >> c)) ? 0x00a0ffa0U
                                                                 : 0x00101018U;
          pix[(8 + r) * W + (cx + c)] = col;
        }
      cx += 8;
      t++;
    }
  }
  /* prompt + line */
  {
    int cx = 8;
    int cy = 32;
    const char *p = prompt;
    while (*p) {
      int r, c;
      uint8_t ch = (uint8_t)*p;
      for (r = 0; r < 8; r++)
        for (c = 0; c < 8; c++)
          pix[(cy + r) * W + (cx + c)] = (atto_wl_font8x8[ch][r] & (0x80U >> c))
                                             ? 0x00e0e0e0U
                                             : 0x00101018U;
      cx += 8;
      p++;
    }
    for (size_t i = 0; i < line_len; i++) {
      int r, c;
      uint8_t ch = (uint8_t)line[i];
      for (r = 0; r < 8; r++)
        for (c = 0; c < 8; c++)
          pix[(cy + r) * W + (cx + c)] = (atto_wl_font8x8[ch][r] & (0x80U >> c))
                                             ? 0x00ffffffU
                                             : 0x00101018U;
      cx += 8;
    }
  }
}

static void save(void) {
  int fd = open(PATH, O_WRONLY | O_CREAT | O_TRUNC, 0644);
  size_t off = 0;
  size_t len = sizeof(pix);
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

static void send_commit(int fd) {
  struct wl_msg m;
  /* attach */
  wl_msg_init(&m, 110 /* surface */, WL_SURFACE_ATTACH);
  wl_msg_put_u32(&m, 120 /* buffer */);
  wl_msg_put_i32(&m, 0);
  wl_msg_put_i32(&m, 0);
  wl_send(&m, fd);
  /* commit */
  wl_msg_init(&m, 110, WL_SURFACE_COMMIT);
  wl_send(&m, fd);
  wl_flush(fd);
}

int main(void) {
  int fd = wl_connect(5000);
  struct wl_msg m;
  uint8_t buf[1024];
  size_t have = 0;
  if (fd < 0) {
    fprintf(stderr, "wl_term: connect failed\n");
    return 1;
  }
  /* get_registry */
  wl_msg_init(&m, WL_DISPLAY_ID, WL_DISPLAY_GET_REGISTRY);
  wl_msg_put_u32(&m, 2);
  wl_send(&m, fd);
  /* bind compositor */
  wl_msg_init(&m, 2, WL_REGISTRY_BIND);
  wl_msg_put_u32(&m, WL_NAME_COMPOSITOR);
  wl_msg_put_str(&m, "wl_compositor");
  wl_msg_put_u32(&m, 4);
  wl_msg_put_u32(&m, 3);
  wl_send(&m, fd);
  /* bind shm */
  wl_msg_init(&m, 2, WL_REGISTRY_BIND);
  wl_msg_put_u32(&m, WL_NAME_SHM);
  wl_msg_put_str(&m, "wl_shm");
  wl_msg_put_u32(&m, 1);
  wl_msg_put_u32(&m, 4);
  wl_send(&m, fd);
  /* bind seat */
  wl_msg_init(&m, 2, WL_REGISTRY_BIND);
  wl_msg_put_u32(&m, WL_NAME_SEAT);
  wl_msg_put_str(&m, "wl_seat");
  wl_msg_put_u32(&m, 7);
  wl_msg_put_u32(&m, 5);
  wl_send(&m, fd);
  /* bind xdg_wm_base */
  wl_msg_init(&m, 2, WL_REGISTRY_BIND);
  wl_msg_put_u32(&m, WL_NAME_XDG_WM_BASE);
  wl_msg_put_str(&m, "xdg_wm_base");
  wl_msg_put_u32(&m, 2);
  wl_msg_put_u32(&m, 6);
  wl_send(&m, fd);
  /* create surface */
  wl_msg_init(&m, 3, WL_COMPOSITOR_CREATE_SURFACE);
  wl_msg_put_u32(&m, 110);
  wl_send(&m, fd);
  /* get xdg surface */
  wl_msg_init(&m, 6, XDG_WM_BASE_GET_XDG_SURFACE);
  wl_msg_put_u32(&m, 111);
  wl_msg_put_u32(&m, 110);
  wl_send(&m, fd);
  /* get toplevel */
  wl_msg_init(&m, 111, XDG_SURFACE_GET_TOPLEVEL);
  wl_msg_put_u32(&m, 112);
  wl_send(&m, fd);
  /* create pool (deviation: path string instead of fd) */
  wl_msg_init(&m, 4, WL_SHM_CREATE_POOL);
  wl_msg_put_u32(&m, 130);
  wl_msg_put_str(&m, PATH);
  wl_msg_put_u32(&m, (uint32_t)sizeof(pix));
  wl_send(&m, fd);
  /* create buffer */
  wl_msg_init(&m, 130, WL_SHM_POOL_CREATE_BUFFER);
  wl_msg_put_u32(&m, 120);
  wl_msg_put_u32(&m, 0);
  wl_msg_put_i32(&m, W);
  wl_msg_put_i32(&m, H);
  wl_msg_put_i32(&m, W * 4);
  wl_msg_put_u32(&m, WL_SHM_FORMAT_XRGB8888);
  wl_send(&m, fd);
  /* get keyboard */
  wl_msg_init(&m, 5, WL_SEAT_GET_KEYBOARD);
  wl_msg_put_u32(&m, 150);
  wl_send(&m, fd);

  draw();
  save();
  send_commit(fd);
  printf("wl_term: ready\n");
  fflush(stdout);

  /* wait for socket messages and stdin keys */
  for (;;) {
    fd_set rfds;
    int maxfd = fd > 0 ? fd : 0;
    struct timeval tv;
    FD_ZERO(&rfds);
    FD_SET(fd, &rfds);
    FD_SET(0, &rfds);
    tv.tv_sec = 1;
    tv.tv_usec = 0;
    if (select(maxfd + 1, &rfds, NULL, NULL, &tv) < 0)
      continue;
    if (FD_ISSET(0, &rfds)) {
      char c;
      ssize_t rr = read(0, &c, 1);
      if (rr > 0 && c >= 32 && c < 127 && line_len + 1 < sizeof(line)) {
        line[line_len++] = c;
        line[line_len] = '\0';
        draw();
        save();
        send_commit(fd);
        printf("wl_term: key %c\n", c);
        fflush(stdout);
      }
    }
    if (FD_ISSET(fd, &rfds)) {
      ssize_t r = read(fd, buf + have, sizeof(buf) - have);
      if (r <= 0)
        break;
      have += (size_t)r;
      while (have >= 8) {
        uint32_t hdr1 = *(uint32_t *)(buf + 4);
        uint32_t msg_size = hdr1 >> 16;
        uint16_t opcode = (uint16_t)(hdr1 & 0xffffU);
        uint32_t obj = *(uint32_t *)buf;
        if (msg_size < 8 || msg_size > sizeof(buf)) {
          have = 0;
          break;
        }
        if (have < msg_size)
          break;
        if (obj == 150 && opcode == WL_KEYBOARD_KEY && msg_size >= 24) {
          uint32_t key = *(uint32_t *)(buf + 16);
          uint32_t state = *(uint32_t *)(buf + 20);
          if (state == 1 && key >= 32 && key < 127 &&
              line_len + 1 < sizeof(line)) {
            line[line_len++] = (char)key;
            line[line_len] = '\0';
            draw();
            save();
            send_commit(fd);
            printf("wl_term: key %c\n", (char)key);
            fflush(stdout);
          }
        }
        memmove(buf, buf + msg_size, have - msg_size);
        have -= msg_size;
      }
    }
  }
  close(fd);
  return 0;
}
