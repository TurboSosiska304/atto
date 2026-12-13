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
  int32_t x, y, w, h;
  char shm_path[128];
  uint32_t shm_offset;
  uint32_t shm_stride;
};

static int g_gpu_fd = -1;
static uint32_t *g_fb;
static uint32_t g_w, g_h, g_pitch_pixels, g_handle;
static int g_client = -1;
static uint32_t g_next_serial = 1;
static uint32_t g_kbd_id;
static struct surface g_surfaces[8];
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
  struct wl_msg m;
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
  for (i = 0; i < 8; i++)
    if (g_surfaces[i].id != 0)
      n++;
  for (i = 0; i < 8; i++)
    if (g_surfaces[i].id == 0) {
      memset(&g_surfaces[i], 0, sizeof(g_surfaces[i]));
      g_surfaces[i].id = id;
      g_surfaces[i].x = 40 + n * 340;
      g_surfaces[i].y = 40;
      return &g_surfaces[i];
    }
  return NULL;
}

static void compose(void) {
  size_t i;
  fb_fill(0x00101820U);
  fb_text(8, 8, "atto wayland", 0x00e0e0e0U, 0x00101820U);
  for (i = 0; i < 8; i++) {
    struct surface *s = &g_surfaces[i];
    int fd;
    struct stat st;
    uint8_t *buf;
    ssize_t n;
    int32_t y, x;
    if (s->id == 0 || s->shm_path[0] == '\0' || s->w <= 0 || s->h <= 0)
      continue;
    fd = open(s->shm_path, O_RDONLY);
    if (fd < 0)
      continue;
    if (fstat(fd, &st) < 0 || st.st_size <= 0) {
      close(fd);
      continue;
    }
    buf = (uint8_t *)malloc((size_t)st.st_size);
    if (!buf) {
      close(fd);
      continue;
    }
    n = read(fd, buf, (size_t)st.st_size);
    close(fd);
    if (n <= 0) {
      free(buf);
      continue;
    }
    for (y = 0; y < s->h; y++) {
      int32_t dy = s->y + y;
      if (dy < 0 || (uint32_t)dy >= g_h)
        continue;
      for (x = 0; x < s->w; x++) {
        int32_t dx = s->x + x;
        size_t off = (size_t)s->shm_offset + (size_t)y * (size_t)s->shm_stride +
                     (size_t)x * 4;
        uint32_t px;
        if (dx < 0 || (uint32_t)dx >= g_w)
          continue;
        if (off + 4 > (size_t)n)
          continue;
        memcpy(&px, buf + off, 4);
        g_fb[(uint32_t)dy * g_pitch_pixels + (uint32_t)dx] = px;
      }
    }
    free(buf);
  }
  gpu_flip();
}

static void handle_message(uint32_t obj, uint16_t op, const uint8_t *p,
                           uint32_t size) {
  struct wl_msg m;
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
  if (op == WL_COMPOSITOR_CREATE_SURFACE && obj != 2 && obj != WL_DISPLAY_ID) {
    uint32_t new_id = wl_rd_u32(p);
    alloc_surface(new_id);
    return;
  }
  /* seat.get_keyboard */
  if (op == WL_SEAT_GET_KEYBOARD) {
    uint32_t kid = wl_rd_u32(p);
    g_kbd_id = kid;
    wl_msg_init(&m, kid, WL_KEYBOARD_KEYMAP);
    wl_msg_put_u32(&m, WL_KEYBOARD_KEYMAP_FORMAT_NO_KEYMAP);
    wl_msg_put_i32(&m, 0);
    wl_msg_put_u32(&m, 0);
    send_msg(&m);
    return;
  }
  /* seat.get_pointer */ if (op == WL_SEAT_GET_POINTER)
    return;
  /* shm.create_pool: new_id, path(string), size(u32) -- DEVIATION: path string
   * instead of fd */
  if (op == WL_SHM_CREATE_POOL) {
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
  if (op == WL_SHM_POOL_CREATE_BUFFER || (obj == g_pool_id && op == 0)) {
    uint32_t new_id = wl_rd_u32(p);
    uint32_t off = wl_rd_u32(p + 4);
    int32_t w = wl_rd_i32(p + 8);
    int32_t h = wl_rd_i32(p + 12);
    int32_t stride = wl_rd_i32(p + 16); /* format ignored */
    (void)wl_rd_u32(p + 20);
    /* attach buffer info to the first surface that has no buffer yet, or store
     * globally */
    /* we encode buffer as a surface association by storing in a static: use buf
     * id as index hack */
    /* simpler: store on surface 0 if exists */
    size_t i;
    for (i = 0; i < 8; i++) {
      if (g_surfaces[i].id != 0 && g_surfaces[i].w == 0) {
        g_surfaces[i].buf_id = new_id;
        g_surfaces[i].shm_offset = off;
        g_surfaces[i].w = w;
        g_surfaces[i].h = h;
        g_surfaces[i].shm_stride = (uint32_t)stride;
        strncpy(g_surfaces[i].shm_path, g_pool_path,
                sizeof(g_surfaces[i].shm_path) - 1);
        break;
      }
    }
    /* also try any surface */ if (i == 8) {
      for (i = 0; i < 8; i++) {
        if (g_surfaces[i].id != 0) {
          g_surfaces[i].buf_id = new_id;
          g_surfaces[i].shm_offset = off;
          g_surfaces[i].w = w;
          g_surfaces[i].h = h;
          g_surfaces[i].shm_stride = (uint32_t)stride;
          strncpy(g_surfaces[i].shm_path, g_pool_path,
                  sizeof(g_surfaces[i].shm_path) - 1);
          break;
        }
      }
    }
    return;
  }
  /* xdg_wm_base.get_xdg_surface */ if (op == XDG_WM_BASE_GET_XDG_SURFACE)
    return;
  /* xdg_wm_base.pong */ if (op == XDG_WM_BASE_PONG)
    return;
  /* xdg_surface.get_toplevel */ if (op == XDG_SURFACE_GET_TOPLEVEL) {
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
  /* xdg_surface.ack_configure */ if (op == XDG_SURFACE_ACK_CONFIGURE)
    return;
  /* xdg_toplevel.set_title/set_app_id */ if (op == XDG_TOPLEVEL_SET_TITLE ||
                                              op == 1)
    return;
  /* surface.attach */ if (op == WL_SURFACE_ATTACH) {
    uint32_t buf = wl_rd_u32(p);
    struct surface *s = find_surface(obj);
    if (s) {
      s->buf_id = buf;
    }
    return;
  }
  /* surface.commit */ if (op == WL_SURFACE_COMMIT) {
    compose();
    {
      struct surface *s = find_surface(obj);
      if (s && s->buf_id) {
        wl_msg_init(&m, s->buf_id, WL_BUFFER_RELEASE);
        send_msg(&m);
      }
    }
    return;
  }
  /* surface.damage */ if (op == WL_SURFACE_DAMAGE || op == 9)
    return;
  /* surface.destroy */ if (op == WL_SURFACE_DESTROY) {
    struct surface *s = find_surface(obj);
    if (s)
      memset(s, 0, sizeof(*s));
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
  sfd = socket(AF_INET, SOCK_STREAM, 0);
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
  if (listen(sfd, 4) < 0) {
    perror("listen");
    return 1;
  }
  printf("wl: compositor ready\n");
  fflush(stdout);
  for (;;) {
    struct pollfd pfds[6];
    int nfds = 0;
    int map[6];
    pfds[nfds].fd = sfd;
    pfds[nfds].events = POLLIN;
    pfds[nfds].revents = 0;
    map[nfds] = -2;
    nfds++;
    pfds[nfds].fd = 0;
    pfds[nfds].events = POLLIN;
    pfds[nfds].revents = 0;
    map[nfds] = -3;
    nfds++;
    for (i = 0; i < 4; i++) {
      if (g_clients[i].fd >= 0) {
        pfds[nfds].fd = g_clients[i].fd;
        pfds[nfds].events = POLLIN;
        pfds[nfds].revents = 0;
        map[nfds] = i;
        nfds++;
      }
    }
    if (poll(pfds, nfds, 100) < 0) {
      if (errno == EINTR)
        continue;
      break;
    }
    for (i = 0; i < nfds; i++) {
      if (map[i] == -3 && (pfds[i].revents & POLLIN)) {
        char c;
        ssize_t r = read(0, &c, 1);
        if (r > 0 && g_kbd_id != 0) {
          struct wl_msg m;
          uint32_t serial = g_next_serial++;
          uint32_t key = (uint32_t)(unsigned char)c;
          /* send to last active client */
          int j;
          for (j = 3; j >= 0; j--)
            if (g_clients[j].fd >= 0) {
              g_client = g_clients[j].fd;
              break;
            }
          if (g_client >= 0) {
            wl_msg_init(&m, g_kbd_id, WL_KEYBOARD_KEY);
            wl_msg_put_u32(&m, serial);
            wl_msg_put_u32(&m, 0);
            wl_msg_put_u32(&m, key);
            wl_msg_put_u32(&m, 1);
            send_msg(&m);
            wl_msg_init(&m, g_kbd_id, WL_KEYBOARD_KEY);
            wl_msg_put_u32(&m, serial + 1);
            wl_msg_put_u32(&m, 0);
            wl_msg_put_u32(&m, key);
            wl_msg_put_u32(&m, 0);
            send_msg(&m);
            g_next_serial++;
            printf("wl: key %u\n", (unsigned)key);
            fflush(stdout);
          }
        }
      } else if (map[i] == -2 && (pfds[i].revents & POLLIN)) {
        int cfd = accept(sfd, NULL, NULL);
        if (cfd >= 0) {
          int slot;
          for (slot = 0; slot < 4; slot++)
            if (g_clients[slot].fd < 0)
              break;
          if (slot == 4) {
            close(cfd);
          } else {
            g_clients[slot].fd = cfd;
            g_clients[slot].have = 0;
            g_client = cfd;
            printf("wl: client connected\n");
            fflush(stdout);
          }
        }
      } else if (map[i] >= 0 &&
                 (pfds[i].revents & (POLLIN | POLLHUP | POLLERR))) {
        int idx = map[i];
        struct client *cl = &g_clients[idx];
        if (pfds[i].revents & POLLIN) {
          ssize_t r =
              read(cl->fd, cl->buf + cl->have, sizeof(cl->buf) - cl->have);
          if (r <= 0) {
            printf("wl: client disconnected\n");
            fflush(stdout);
            drop_client(idx);
            continue;
          }
          cl->have += (size_t)r;
          g_client = cl->fd;
          while (cl->have >= 8) {
            uint32_t hdr0 = *(uint32_t *)cl->buf;
            uint32_t hdr1 = *(uint32_t *)(cl->buf + 4);
            uint32_t msg_size = hdr1 >> 16;
            uint16_t opcode = (uint16_t)(hdr1 & 0xffffU);
            if (msg_size < 8 || msg_size > sizeof(cl->buf)) {
              cl->have = 0;
              break;
            }
            if (cl->have < msg_size)
              break;
            handle_message(hdr0, opcode, cl->buf + 8, msg_size - 8);
            memmove(cl->buf, cl->buf + msg_size, cl->have - msg_size);
            cl->have -= msg_size;
          }
        } else {
          printf("wl: client disconnected\n");
          fflush(stdout);
          drop_client(idx);
        }
      }
    }
  }
  close(sfd);
  return 0;
}
