/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include "font8x8.h"
#include "wl_proto.h"

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

#define ATTO_GPU_IOCTL_GET_INFO 0x6440
#define ATTO_GPU_IOCTL_CREATE_DUMB 0x6441
#define ATTO_GPU_IOCTL_MAP_DUMB 0x6442
#define ATTO_GPU_IOCTL_SET_SCANOUT 0x6444
#define ATTO_GPU_IOCTL_PAGE_FLIP 0x6445

struct atto_gpu_info {
  uint32_t width, height, pitch, bpp, format, reserved[3];
};
struct atto_gpu_create_dumb {
  uint32_t width, height, bpp, handle, pitch, size;
};
struct atto_gpu_map_dumb {
  uint32_t handle, reserved;
  uint64_t offset;
};
struct atto_gpu_scanout {
  uint32_t handle, x, y, width, height;
};
struct atto_gpu_handle {
  uint32_t handle, reserved;
};

struct surface {
  uint32_t id;
  uint32_t buf_id;
  int32_t x;
  int32_t y;
};

struct wl_buffer {
  uint32_t id;
  int32_t w;
  int32_t h;
  uint32_t stride;
  uint32_t offset;
  char path[128];
};

static int g_gpu_fd = -1;
static uint32_t *g_fb;
static uint32_t g_w, g_h, g_pitch_pixels, g_handle;
static int g_client = -1;
static uint32_t g_next_serial = 1;
static uint32_t g_kbd_id;
static struct surface g_surfaces[8];
static struct wl_buffer g_buffers[8];
static char g_pool_path[128];
static uint32_t g_pool_id;

static int gpu_init(void) {
  struct atto_gpu_info info;
  struct atto_gpu_create_dumb create;
  struct atto_gpu_map_dumb map;
  struct atto_gpu_scanout scan;
  struct atto_gpu_handle flip;
  void *ptr;
  g_gpu_fd = open("/dev/dri/card0", O_RDWR);
  if (g_gpu_fd < 0)
    return -1;
  memset(&info, 0, sizeof(info));
  if (ioctl(g_gpu_fd, ATTO_GPU_IOCTL_GET_INFO, &info) < 0)
    return -1;
  memset(&create, 0, sizeof(create));
  create.width = info.width;
  create.height = info.height;
  create.bpp = 32;
  if (ioctl(g_gpu_fd, ATTO_GPU_IOCTL_CREATE_DUMB, &create) < 0)
    return -1;
  memset(&map, 0, sizeof(map));
  map.handle = create.handle;
  if (ioctl(g_gpu_fd, ATTO_GPU_IOCTL_MAP_DUMB, &map) < 0)
    return -1;
  ptr = mmap(NULL, create.size, PROT_READ | PROT_WRITE, MAP_SHARED, g_gpu_fd,
             (off_t)map.offset);
  if (ptr == MAP_FAILED)
    return -1;
  memset(&scan, 0, sizeof(scan));
  scan.handle = create.handle;
  scan.width = create.width;
  scan.height = create.height;
  if (ioctl(g_gpu_fd, ATTO_GPU_IOCTL_SET_SCANOUT, &scan) < 0)
    return -1;
  memset(&flip, 0, sizeof(flip));
  flip.handle = create.handle;
  if (ioctl(g_gpu_fd, ATTO_GPU_IOCTL_PAGE_FLIP, &flip) < 0)
    return -1;
  g_fb = (uint32_t *)ptr;
  g_w = info.width;
  g_h = info.height;
  g_pitch_pixels = create.pitch / 4;
  g_handle = create.handle;
  return 0;
}
static void gpu_flip(void) {
  struct atto_gpu_handle flip;
  memset(&flip, 0, sizeof(flip));
  flip.handle = g_handle;
  ioctl(g_gpu_fd, ATTO_GPU_IOCTL_PAGE_FLIP, &flip);
}
static void fb_fill(uint32_t color) {
  uint32_t y, x;
  for (y = 0; y < g_h; y++)
    for (x = 0; x < g_w; x++)
      g_fb[y * g_pitch_pixels + x] = color;
}
static void fb_glyph(int32_t x, int32_t y, char c, uint32_t fg, uint32_t bg) {
  const uint8_t *g;
  int row, col;
  uint8_t ch = (uint8_t)c;
  if (ch > 127)
    ch = '?';
  g = atto_wl_font8x8[ch];
  for (row = 0; row < 8; row++)
    for (col = 0; col < 8; col++) {
      uint32_t color = (g[row] & (uint8_t)(0x80U >> col)) ? fg : bg;
      int32_t px = x + col, py = y + row;
      if (px < 0 || py < 0 || (uint32_t)px >= g_w || (uint32_t)py >= g_h)
        continue;
      g_fb[(uint32_t)py * g_pitch_pixels + (uint32_t)px] = color;
    }
}
static void fb_text(int32_t x, int32_t y, const char *s, uint32_t fg,
                    uint32_t bg) {
  int32_t cx = x;
  while (*s) {
    fb_glyph(cx, y, *s, fg, bg);
    cx += 8;
    s++;
  }
}

static int send_all(int fd, const void *buf, size_t len) {
  const uint8_t *p = (const uint8_t *)buf;
  size_t off = 0;
  while (off < len) {
    ssize_t r = write(fd, p + off, len - off);
    if (r < 0) {
      if (errno == EINTR)
        continue;
      return -1;
    }
    off += (size_t)r;
  }
  return 0;
}
static void send_msg(struct wl_msg *m) {
  if (g_client < 0)
    return;
  wl_msg_finish(m);
  (void)send_all(g_client, m->buf, m->len);
}
static void post_global(uint32_t name, const char *iface, uint32_t ver) {
  static struct wl_msg m;
  wl_msg_init(&m, 2, WL_REGISTRY_GLOBAL);
  wl_msg_put_u32(&m, name);
  wl_msg_put_str(&m, iface);
  wl_msg_put_u32(&m, ver);
  send_msg(&m);
}

static struct surface *find_surface(uint32_t id) {
  size_t i;
  for (i = 0; i < 8; i++)
    if (g_surfaces[i].id == id)
      return &g_surfaces[i];
  return NULL;
}
static struct surface *alloc_surface(uint32_t id) {
  size_t i;
  int n = 0;
  struct surface *existing = find_surface(id);
  if (existing != NULL)
    return existing;
  for (i = 0; i < 8; i++)
    if (g_surfaces[i].id != 0)
      n++;
  for (i = 0; i < 8; i++)
    if (g_surfaces[i].id == 0) {
      memset(&g_surfaces[i], 0, sizeof(g_surfaces[i]));
      g_surfaces[i].id = id;
      g_surfaces[i].x = 40 + n * 320;
      g_surfaces[i].y = 40;
      return &g_surfaces[i];
    }
  return NULL;
}

static struct wl_buffer *find_buffer(uint32_t id) {
  size_t i;
  for (i = 0; i < 8; i++)
    if (g_buffers[i].id == id)
      return &g_buffers[i];
  return NULL;
}

static struct wl_buffer *alloc_buffer(uint32_t id) {
  size_t i;
  struct wl_buffer *existing = find_buffer(id);
  if (existing != NULL)
    return existing;
  for (i = 0; i < 8; i++)
    if (g_buffers[i].id == 0) {
      memset(&g_buffers[i], 0, sizeof(g_buffers[i]));
      g_buffers[i].id = id;
      return &g_buffers[i];
    }
  return NULL;
}

static void compose(void) {
  size_t i;
  fb_fill(0x00101820U);
  fb_text(8, 8, "atto wayland", 0x00e0e0e0U, 0x00101820U);
  for (i = 0; i < 8; i++) {
    struct surface *s = &g_surfaces[i];
    struct wl_buffer *b;
    int fd;
    uint8_t *buf;
    ssize_t n;
    int32_t y;
    int32_t x;
    size_t want;
    size_t got;

    if (s->id == 0 || s->buf_id == 0)
      continue;
    b = find_buffer(s->buf_id);
    if (b == NULL || b->path[0] == '\0' || b->w <= 0 || b->h <= 0)
      continue;
    want = (size_t)b->offset + (size_t)b->h * (size_t)b->stride;
    fd = open(b->path, O_RDONLY);
    if (fd < 0)
      continue;
    buf = (uint8_t *)malloc(want);
    if (buf == NULL) {
      close(fd);
      continue;
    }
    got = 0;
    while (got < want) {
      ssize_t rr = read(fd, buf + got, want - got);
      if (rr <= 0)
        break;
      got += (size_t)rr;
    }
    close(fd);
    n = (ssize_t)got;
    if (n <= 0) {
      free(buf);
      continue;
    }
    for (y = 0; y < b->h; y++) {
      int32_t dy = s->y + y;
      if (dy < 0 || (uint32_t)dy >= g_h)
        continue;
      for (x = 0; x < b->w; x++) {
        int32_t dx = s->x + x;
        size_t off =
            (size_t)b->offset + (size_t)y * (size_t)b->stride + (size_t)x * 4U;
        uint32_t px;
        if (dx < 0 || (uint32_t)dx >= g_w)
          continue;
        if (off + 4 > (size_t)n)
          continue;
        memcpy(&px, buf + off, 4);
        g_fb[(uint32_t)dy * g_pitch_pixels + (uint32_t)dx] = px | 0xff000000U;
      }
    }
    free(buf);
  }
  gpu_flip();
}

static void handle_message(uint32_t obj, uint16_t op, const uint8_t *p,
                           uint32_t size) {
  static struct wl_msg m;
  (void)size;
  if (obj == WL_DISPLAY_ID && op == WL_DISPLAY_GET_REGISTRY) {
    post_global(WL_NAME_COMPOSITOR, "wl_compositor", 4);
    post_global(WL_NAME_SHM, "wl_shm", 1);
    post_global(WL_NAME_SEAT, "wl_seat", 7);
    post_global(WL_NAME_OUTPUT, "wl_output", 2);
    post_global(WL_NAME_XDG_WM_BASE, "xdg_wm_base", 2);
    return;
  }
  if (obj == WL_DISPLAY_ID && op == WL_DISPLAY_SYNC) {
    uint32_t cb = wl_rd_u32(p);
    wl_msg_init(&m, cb, WL_CALLBACK_DONE);
    wl_msg_put_u32(&m, g_next_serial++);
    send_msg(&m);
    wl_msg_init(&m, WL_DISPLAY_ID, WL_DISPLAY_DELETE_ID);
    wl_msg_put_u32(&m, cb);
    send_msg(&m);
    return;
  }
  if (obj == 2 && op == WL_REGISTRY_BIND) {
    uint32_t name = wl_rd_u32(p);
    uint32_t slen = wl_rd_u32(p + 4);
    uint32_t padded =
        (slen + 3U) & ~3U; /* ver at +8+padded, new_id at +12+padded */
    uint32_t new_id = wl_rd_u32(p + 4 + 4 + padded + 4);
    if (name == WL_NAME_SEAT) {
      wl_msg_init(&m, new_id, WL_SEAT_CAPABILITIES);
      wl_msg_put_u32(&m, WL_SEAT_CAP_KEYBOARD);
      send_msg(&m);
      wl_msg_init(&m, new_id, WL_SEAT_NAME);
      wl_msg_put_str(&m, "seat0");
      send_msg(&m);
    } else if (name == WL_NAME_OUTPUT) {
      wl_msg_init(&m, new_id, WL_OUTPUT_GEOMETRY);
      wl_msg_put_i32(&m, 0);
      wl_msg_put_i32(&m, 0);
      wl_msg_put_i32(&m, (int32_t)g_w);
      wl_msg_put_i32(&m, (int32_t)g_h);
      wl_msg_put_i32(&m, 0);
      wl_msg_put_str(&m, "atto");
      wl_msg_put_str(&m, "virtio-gpu");
      wl_msg_put_i32(&m, 0);
      send_msg(&m);
      wl_msg_init(&m, new_id, WL_OUTPUT_MODE);
      wl_msg_put_u32(&m, WL_OUTPUT_MODE_CURRENT);
      wl_msg_put_i32(&m, (int32_t)g_w);
      wl_msg_put_i32(&m, (int32_t)g_h);
      wl_msg_put_i32(&m, 60000);
      send_msg(&m);
      wl_msg_init(&m, new_id, WL_OUTPUT_DONE);
      send_msg(&m);
    }
    return;
  }
  /* compositor.create_surface */
  if (obj == 3 && op == WL_COMPOSITOR_CREATE_SURFACE) {
    uint32_t new_id = wl_rd_u32(p);
    alloc_surface(new_id);
    return;
  }
  /* seat.get_keyboard */
  if (obj == 5 && op == WL_SEAT_GET_KEYBOARD) {
    uint32_t kid = wl_rd_u32(p);
    g_kbd_id = kid;
    wl_msg_init(&m, kid, WL_KEYBOARD_KEYMAP);
    wl_msg_put_u32(&m, WL_KEYBOARD_KEYMAP_FORMAT_NO_KEYMAP);
    wl_msg_put_i32(&m, 0);
    wl_msg_put_u32(&m, 0);
    send_msg(&m);
    return;
  }
  /* seat.get_pointer */
  if (obj == 5 && op == WL_SEAT_GET_POINTER)
    return;
  /* shm.create_pool: new_id, path(string), size(u32) -- DEVIATION: path string
   * instead of fd */
  if (obj == 4 && op == WL_SHM_CREATE_POOL) {
    uint32_t new_id = wl_rd_u32(p);
    uint32_t slen = wl_rd_u32(p + 4);
    uint32_t n = slen;
    if (n >= sizeof(g_pool_path))
      n = sizeof(g_pool_path) - 1;
    memcpy(g_pool_path, p + 8, n);
    g_pool_path[n] = '\0'; /* strip NUL included */
    g_pool_id = new_id;
    return;
  }
  /* shm_pool.create_buffer: new_id, offset, w, h, stride, format */
  if ((obj == g_pool_id || obj == 30 || obj == 130) &&
      op == WL_SHM_POOL_CREATE_BUFFER) {
    uint32_t new_id = wl_rd_u32(p);
    uint32_t off = wl_rd_u32(p + 4);
    int32_t bw = wl_rd_i32(p + 8);
    int32_t bh = wl_rd_i32(p + 12);
    int32_t stride = wl_rd_i32(p + 16);
    struct wl_buffer *b = alloc_buffer(new_id);
    (void)wl_rd_u32(p + 20);
    if (b != NULL) {
      b->offset = off;
      b->w = bw;
      b->h = bh;
      b->stride = (uint32_t)stride;
      strncpy(b->path, g_pool_path, sizeof(b->path) - 1);
      b->path[sizeof(b->path) - 1] = '\0';
    }
    return;
  }
  /* xdg_wm_base.get_xdg_surface / pong */
  if (obj == 6 && (op == XDG_WM_BASE_GET_XDG_SURFACE || op == XDG_WM_BASE_PONG))
    return;
  /* xdg_surface.get_toplevel */
  if ((obj == 11 || obj == 111) && op == XDG_SURFACE_GET_TOPLEVEL) {
    uint32_t top = wl_rd_u32(p);
    uint32_t serial = g_next_serial++;
    wl_msg_init(&m, obj, XDG_SURFACE_CONFIGURE);
    wl_msg_put_u32(&m, serial);
    send_msg(&m);
    wl_msg_init(&m, top, XDG_TOPLEVEL_CONFIGURE);
    wl_msg_put_i32(&m, 0);
    wl_msg_put_i32(&m, 0);
    wl_msg_put_u32(&m, 0);
    send_msg(&m);
    return;
  }
  /* xdg_surface.ack_configure */
  if ((obj == 11 || obj == 111) && op == XDG_SURFACE_ACK_CONFIGURE)
    return;
  /* xdg_toplevel.set_title/set_app_id */
  if ((obj == 12 || obj == 112) && (op == XDG_TOPLEVEL_SET_TITLE || op == 1))
    return;
  /* surface.attach */
  if ((obj == 10 || obj == 110) && op == WL_SURFACE_ATTACH) {
    uint32_t buf = wl_rd_u32(p);
    struct surface *surf = find_surface(obj);
    if (surf != NULL)
      surf->buf_id = buf;
    return;
  }
  /* surface.commit */
  if ((obj == 10 || obj == 110) && op == WL_SURFACE_COMMIT) {
    compose();
    {
      struct surface *surf = find_surface(obj);
      if (surf != NULL && surf->buf_id != 0) {
        wl_msg_init(&m, surf->buf_id, WL_BUFFER_RELEASE);
        send_msg(&m);
      }
    }
    return;
  }
  /* surface.damage */
  if ((obj == 10 || obj == 110) && (op == WL_SURFACE_DAMAGE || op == 9))
    return;
  /* surface.destroy */
  if ((obj == 10 || obj == 110) && op == WL_SURFACE_DESTROY) {
    struct surface *surf = find_surface(obj);
    if (surf != NULL)
      memset(surf, 0, sizeof(*surf));
    return;
  }
  /* buffer.destroy */ if (op == WL_BUFFER_DESTROY)
    return;
}

struct client {
  int fd;
  uint8_t buf[8192];
  size_t have;
};
static struct client g_clients[4];

static void drop_client(int idx) {
  if (g_clients[idx].fd >= 0)
    close(g_clients[idx].fd);
  g_clients[idx].fd = -1;
  g_clients[idx].have = 0;
  if (g_client == g_clients[idx].fd)
    g_client = -1;
  g_client = -1;
}

int main(void) {
  int sfd;
  struct sockaddr_in addr;
  int one = 1;
  int i;
  struct sockaddr_in peer;
  socklen_t peer_len = sizeof(peer);
  int have_peer = 0;
  static uint8_t buf[8192];
  size_t have = 0;

  if (gpu_init() < 0) {
    fprintf(stderr, "wl: gpu init failed\n");
    return 1;
  }
  fb_fill(0x00101820U);
  fb_text(8, 8, "atto wayland", 0x00e0e0e0U, 0x00101820U);
  gpu_flip();
  for (i = 0; i < 4; i++) {
    g_clients[i].fd = -1;
    g_clients[i].have = 0;
  }
  sfd = socket(AF_INET, SOCK_DGRAM, 0);
  if (sfd < 0) {
    perror("socket");
    return 1;
  }
  setsockopt(sfd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
  memset(&addr, 0, sizeof(addr));
  addr.sin_family = AF_INET;
  addr.sin_port = htons(5000);
  addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  if (bind(sfd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
    perror("bind");
    return 1;
  }
  printf("wl: compositor ready\n");
  fflush(stdout);
  g_client = sfd;
  for (;;) {
    struct pollfd pfd;
    ssize_t r;
    struct sockaddr_in from;
    socklen_t from_len = sizeof(from);

    pfd.fd = sfd;
    pfd.events = POLLIN;
    pfd.revents = 0;
    if (poll(&pfd, 1, 100) < 0) {
      if (errno == EINTR)
        continue;
      break;
    }
    if ((pfd.revents & POLLIN) == 0)
      continue;
    r = recvfrom(sfd, buf, sizeof(buf), 0, (struct sockaddr *)&from, &from_len);
    if (r <= 0)
      continue;
    if (!have_peer) {
      peer = from;
      peer_len = from_len;
      have_peer = 1;
      printf("wl: client connected\n");
      fflush(stdout);
    }
    /* reply path: sendto peer */
    /* g_client is sfd; send_msg uses write() which won't work for unconnected
       UDP. So connect the socket to last peer for replies. */
    if (have_peer)
      connect(sfd, (struct sockaddr *)&peer, peer_len);
    g_client = sfd;
    have = (size_t)r;
    /* process one or more messages in datagram */
    {
      size_t off = 0;
      while (off + 8 <= have) {
        uint32_t hdr0 = *(uint32_t *)(buf + off);
        uint32_t hdr1 = *(uint32_t *)(buf + off + 4);
        uint32_t msg_size = hdr1 >> 16;
        uint16_t opcode = (uint16_t)(hdr1 & 0xffffU);
        if (msg_size < 8 || off + msg_size > have)
          break;
        handle_message(hdr0, opcode, buf + off + 8, msg_size - 8);
        off += msg_size;
      }
    }
  }
  close(sfd);
  return 0;
}
