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
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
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

#define MAX_SURFACES 8
#define MAX_BUFFERS 8
#define MAX_CLIENTS 4
#define SLOT_W 300
#define SLOT_H 200

struct client_conn {
  bool active;
  struct sockaddr_in peer;
  socklen_t peer_len;
  uint32_t kbd_id;
  uint32_t ptr_id;
};

struct surface {
  uint32_t id;
  uint32_t buf_id;
  int32_t x;
  int32_t y;
  int32_t slot_w;
  int32_t slot_h;
  int owner;
  bool mapped;
  bool closed;
  uint32_t xdg_surface_id;
  uint32_t toplevel_id;
};

struct wl_buffer {
  uint32_t id;
  int32_t w;
  int32_t h;
  uint32_t stride;
  uint32_t offset;
  char path[128];
};

struct mouse_event {
  int16_t dx;
  int16_t dy;
  uint8_t buttons;
  bool left;
  bool right;
  bool middle;
};

static int g_gpu_fd = -1;
static uint32_t *g_fb;
static uint32_t g_w;
static uint32_t g_h;
static uint32_t g_pitch_pixels;
static uint32_t g_handle;
static int g_sfd = -1;
static uint32_t g_next_serial = 1;
static struct surface g_surfaces[MAX_SURFACES];
static struct wl_buffer g_buffers[MAX_BUFFERS];
static struct client_conn g_clients[MAX_CLIENTS];
static int g_cur_client = -1;
static int g_focus = -1;
static int32_t g_ptr_x = 100;
static int32_t g_ptr_y = 100;
static bool g_ptr_left;
static int g_drag = -1;
static int g_ptr_surface = -1;
static int32_t g_drag_off_x;
static int32_t g_drag_off_y;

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
static void fb_rect(int32_t x, int32_t y, int32_t w, int32_t h, uint32_t c) {
  int32_t yy, xx;
  for (yy = y; yy < y + h; yy++) {
    for (xx = x; xx < x + w; xx++) {
      if (xx < 0 || yy < 0 || (uint32_t)xx >= g_w || (uint32_t)yy >= g_h)
        continue;
      g_fb[(uint32_t)yy * g_pitch_pixels + (uint32_t)xx] = c;
    }
  }
}

static int send_all_peer(int fd, const struct sockaddr_in *peer,
                         socklen_t peer_len, const void *buf, size_t len) {
  const uint8_t *p = (const uint8_t *)buf;
  (void)fd;
  if (g_sfd < 0 || peer == NULL)
    return -1;
  /* UDP datagram: single sendto */
  if (sendto(g_sfd, p, len, 0, (const struct sockaddr *)peer, peer_len) < 0)
    return -1;
  return 0;
}
static void send_msg_to(int ci, struct wl_msg *m) {
  if (ci < 0 || ci >= MAX_CLIENTS || !g_clients[ci].active)
    return;
  wl_msg_finish(m);
  (void)send_all_peer(g_sfd, &g_clients[ci].peer, g_clients[ci].peer_len,
                      m->buf, m->len);
}
static void send_msg_cur(struct wl_msg *m) {
  send_msg_to(g_cur_client, m);
}
static void post_global(uint32_t name, const char *iface, uint32_t ver) {
  static struct wl_msg m;
  wl_msg_init(&m, 2, WL_REGISTRY_GLOBAL);
  wl_msg_put_u32(&m, name);
  wl_msg_put_str(&m, iface);
  wl_msg_put_u32(&m, ver);
  send_msg_cur(&m);
}

static int find_client(const struct sockaddr_in *peer) {
  int i;
  for (i = 0; i < MAX_CLIENTS; i++) {
    if (!g_clients[i].active)
      continue;
    if (g_clients[i].peer.sin_port == peer->sin_port &&
        g_clients[i].peer.sin_addr.s_addr == peer->sin_addr.s_addr)
      return i;
  }
  for (i = 0; i < MAX_CLIENTS; i++) {
    if (!g_clients[i].active) {
      memset(&g_clients[i], 0, sizeof(g_clients[i]));
      g_clients[i].active = true;
      g_clients[i].peer = *peer;
      g_clients[i].peer_len = sizeof(*peer);
      return i;
    }
  }
  return -1;
}

static struct surface *find_surface(uint32_t id) {
  size_t i;
  for (i = 0; i < MAX_SURFACES; i++)
    if (g_surfaces[i].id == id)
      return &g_surfaces[i];
  return NULL;
}
static int surface_index(uint32_t id) {
  size_t i;
  for (i = 0; i < MAX_SURFACES; i++)
    if (g_surfaces[i].id == id)
      return (int)i;
  return -1;
}
static void slot_for_index(int n, int32_t *x, int32_t *y) {
  int col = n % 2;
  int row = n / 2;
  *x = 40 + col * (SLOT_W + 20);
  *y = 40 + row * (SLOT_H + 30);
}
static struct surface *alloc_surface(uint32_t id) {
  size_t i;
  int n = 0;
  struct surface *existing = find_surface(id);
  if (existing != NULL)
    return existing;
  for (i = 0; i < MAX_SURFACES; i++)
    if (g_surfaces[i].id != 0)
      n++;
  for (i = 0; i < MAX_SURFACES; i++)
    if (g_surfaces[i].id == 0) {
      memset(&g_surfaces[i], 0, sizeof(g_surfaces[i]));
      g_surfaces[i].id = id;
      slot_for_index(n, &g_surfaces[i].x, &g_surfaces[i].y);
      g_surfaces[i].slot_w = SLOT_W;
      g_surfaces[i].slot_h = SLOT_H;
      g_surfaces[i].owner = g_cur_client;
      return &g_surfaces[i];
    }
  return NULL;
}
static struct wl_buffer *find_buffer(uint32_t id) {
  size_t i;
  for (i = 0; i < MAX_BUFFERS; i++)
    if (g_buffers[i].id == id)
      return &g_buffers[i];
  return NULL;
}
static struct wl_buffer *alloc_buffer(uint32_t id) {
  size_t i;
  struct wl_buffer *existing = find_buffer(id);
  if (existing != NULL)
    return existing;
  for (i = 0; i < MAX_BUFFERS; i++)
    if (g_buffers[i].id == 0) {
      memset(&g_buffers[i], 0, sizeof(g_buffers[i]));
      g_buffers[i].id = id;
      return &g_buffers[i];
    }
  return NULL;
}

static void send_configure(struct surface *s) {
  static struct wl_msg m;
  uint32_t serial;
  if (s == NULL || s->xdg_surface_id == 0 || s->toplevel_id == 0)
    return;
  if (s->owner < 0 || s->owner >= MAX_CLIENTS || !g_clients[s->owner].active)
    return;
  serial = g_next_serial++;
  wl_msg_init(&m, s->xdg_surface_id, XDG_SURFACE_CONFIGURE);
  wl_msg_put_u32(&m, serial);
  send_msg_to(s->owner, &m);
  wl_msg_init(&m, s->toplevel_id, XDG_TOPLEVEL_CONFIGURE);
  wl_msg_put_i32(&m, s->slot_w);
  wl_msg_put_i32(&m, s->slot_h);
  wl_msg_put_u32(&m, 0);
  send_msg_to(s->owner, &m);
}

static const char *surface_name(const struct surface *s) {
  if (s == NULL)
    return "none";
  /* best-effort stable names by known ids */
  if (s->id == 110)
    return "wl_term";
  if (s->id == 10)
    return "wl_view";
  return "window";
}

static void focus_surface(int idx) {
  static struct wl_msg m;
  struct surface *old_s;
  struct surface *new_s;
  int old = g_focus;
  if (idx < 0 || idx >= MAX_SURFACES || g_surfaces[idx].id == 0)
    return;
  if (g_focus == idx)
    return;
  old_s = (old >= 0 && old < MAX_SURFACES) ? &g_surfaces[old] : NULL;
  new_s = &g_surfaces[idx];
  if (old_s != NULL && old_s->owner >= 0 && g_clients[old_s->owner].active &&
      g_clients[old_s->owner].kbd_id != 0) {
    wl_msg_init(&m, g_clients[old_s->owner].kbd_id, WL_KEYBOARD_LEAVE);
    wl_msg_put_u32(&m, g_next_serial++);
    wl_msg_put_u32(&m, old_s->id);
    send_msg_to(old_s->owner, &m);
  }
  g_focus = idx;
  if (new_s->owner >= 0 && g_clients[new_s->owner].active &&
      g_clients[new_s->owner].kbd_id != 0) {
    wl_msg_init(&m, g_clients[new_s->owner].kbd_id, WL_KEYBOARD_ENTER);
    wl_msg_put_u32(&m, g_next_serial++);
    wl_msg_put_u32(&m, new_s->id);
    wl_msg_put_u32(&m, 0); /* keys array: empty */
    send_msg_to(new_s->owner, &m);
  }
  printf("wl: focus %s\n", surface_name(new_s));
  fflush(stdout);
}

static void ensure_focus(void) {
  int i;
  int pick = -1;
  if (g_focus >= 0 && g_focus < MAX_SURFACES && g_surfaces[g_focus].id != 0 &&
      g_surfaces[g_focus].mapped && !g_surfaces[g_focus].closed)
    return;
  g_focus = -1;
  /* Prefer wl_term for deterministic demo keyboard routing. */
  for (i = 0; i < MAX_SURFACES; i++) {
    if (g_surfaces[i].id == 110 && g_surfaces[i].mapped &&
        !g_surfaces[i].closed) {
      pick = i;
      break;
    }
  }
  if (pick < 0) {
    for (i = 0; i < MAX_SURFACES; i++) {
      if (g_surfaces[i].id != 0 && g_surfaces[i].mapped &&
          !g_surfaces[i].closed) {
        pick = i;
        break;
      }
    }
  }
  if (pick < 0)
    return;
  g_focus = pick;
  printf("wl: focus %s\n", surface_name(&g_surfaces[pick]));
  fflush(stdout);
  if (g_surfaces[pick].owner >= 0 && g_clients[g_surfaces[pick].owner].active &&
      g_clients[g_surfaces[pick].owner].kbd_id != 0) {
    static struct wl_msg m;
    wl_msg_init(&m, g_clients[g_surfaces[pick].owner].kbd_id,
                WL_KEYBOARD_ENTER);
    wl_msg_put_u32(&m, g_next_serial++);
    wl_msg_put_u32(&m, g_surfaces[pick].id);
    wl_msg_put_u32(&m, 0);
    send_msg_to(g_surfaces[pick].owner, &m);
  }
}

static void cycle_focus(void) {
  int i;
  int start = g_focus;
  for (i = 1; i <= MAX_SURFACES; i++) {
    int idx = (start + i) % MAX_SURFACES;
    if (g_surfaces[idx].id != 0 && g_surfaces[idx].mapped &&
        !g_surfaces[idx].closed) {
      focus_surface(idx);
      return;
    }
  }
}

static void compose(void) {
  size_t i;
  char status[96];

  fb_fill(0x00101820U);
  fb_text(8, 8, "atto wayland wm", 0x00e0e0e0U, 0x00101820U);
  snprintf(status, sizeof(status), "focus: %s  (Tab switches)",
           (g_focus >= 0 && g_focus < MAX_SURFACES)
               ? surface_name(&g_surfaces[g_focus])
               : "none");
  fb_text(8, 20, status, 0x00a0c0a0U, 0x00101820U);

  for (i = 0; i < MAX_SURFACES; i++) {
    struct surface *s = &g_surfaces[i];
    struct wl_buffer *b;
    int fd;
    uint32_t border;
    const char *name;
    int32_t y;

    if (s->id == 0 || s->buf_id == 0 || !s->mapped || s->closed)
      continue;
    b = find_buffer(s->buf_id);
    if (b == NULL || b->path[0] == '\0' || b->w <= 0 || b->h <= 0)
      continue;

    name = surface_name(s);
    border = ((int)i == g_focus) ? 0x00a0ffa0U : 0x00406080U;
    fb_rect(s->x - 2, s->y - 14, s->slot_w + 4, s->slot_h + 16, border);
    fb_rect(s->x, s->y, s->slot_w, s->slot_h, 0x00101018U);
    fb_text(s->x + 2, s->y - 12, name, 0x00101820U, border);

    fd = open(b->path, O_RDONLY);
    if (fd < 0)
      continue;
    /* skip offset */
    if (b->offset > 0) {
      uint32_t left = b->offset;
      char tmp[64];
      while (left > 0) {
        size_t chunk = left < sizeof(tmp) ? left : sizeof(tmp);
        ssize_t rr = read(fd, tmp, chunk);
        if (rr <= 0)
          break;
        left -= (uint32_t)rr;
      }
    }
    for (y = 0; y < b->h && y < s->slot_h; y++) {
      uint32_t row[512];
      size_t need = (size_t)b->stride;
      size_t got = 0;
      int32_t x;
      if (need > sizeof(row))
        need = sizeof(row);
      while (got < need) {
        ssize_t rr = read(fd, (uint8_t *)row + got, need - got);
        if (rr <= 0)
          break;
        got += (size_t)rr;
      }
      if (got < (size_t)b->w * 4U)
        continue;
      for (x = 0; x < b->w && x < s->slot_w; x++) {
        int32_t dx = s->x + x;
        int32_t dy = s->y + y;
        if (dx < 0 || dy < 0 || (uint32_t)dx >= g_w || (uint32_t)dy >= g_h)
          continue;
        g_fb[(uint32_t)dy * g_pitch_pixels + (uint32_t)dx] =
            row[x] | 0xff000000U;
      }
      /* skip remaining stride bytes if stride > sizeof(row) */
      /* (not expected for our clients) */
    }
    close(fd);
  }

  /* pointer cursor */
  fb_rect(g_ptr_x, g_ptr_y, 2, 12, 0x00ffffffU);
  fb_rect(g_ptr_x, g_ptr_y, 8, 2, 0x00ffffffU);
  fb_rect(g_ptr_x + 1, g_ptr_y + 1, 1, 10, 0x00000000U);
  fb_rect(g_ptr_x + 1, g_ptr_y + 1, 6, 1, 0x00000000U);

  gpu_flip();
}

static int surface_at(int32_t x, int32_t y) {
  int i;
  /* topmost is last mapped drawn; check reverse */
  for (i = MAX_SURFACES - 1; i >= 0; i--) {
    struct surface *s = &g_surfaces[i];
    if (s->id == 0 || !s->mapped || s->closed)
      continue;
    if (x >= s->x && x < s->x + s->slot_w && y >= s->y - 12 &&
        y < s->y + s->slot_h)
      return i;
  }
  return -1;
}

static void send_pointer_motion(int idx, int32_t sx, int32_t sy) {
  static struct wl_msg m;
  struct surface *s;
  struct client_conn *c;
  if (idx < 0)
    return;
  s = &g_surfaces[idx];
  c = &g_clients[s->owner];
  if (!c->active || c->ptr_id == 0)
    return;
  wl_msg_init(&m, c->ptr_id, 2 /* wl_pointer.motion */);
  wl_msg_put_u32(&m, 0); /* time */
  wl_msg_put_i32(&m, sx * 256);
  wl_msg_put_i32(&m, sy * 256);
  send_msg_to(s->owner, &m);
}

static void send_pointer_button(int idx, uint32_t button, uint32_t state) {
  static struct wl_msg m;
  struct surface *s;
  struct client_conn *c;
  if (idx < 0)
    return;
  s = &g_surfaces[idx];
  c = &g_clients[s->owner];
  if (!c->active || c->ptr_id == 0)
    return;
  wl_msg_init(&m, c->ptr_id, 3 /* wl_pointer.button */);
  wl_msg_put_u32(&m, g_next_serial++);
  wl_msg_put_u32(&m, 0); /* time */
  wl_msg_put_u32(&m, button);
  wl_msg_put_u32(&m, state);
  send_msg_to(s->owner, &m);
}

static void send_pointer_enter(int idx) {
  static struct wl_msg m;
  struct surface *s;
  struct client_conn *c;
  int32_t sx;
  int32_t sy;
  if (idx < 0)
    return;
  s = &g_surfaces[idx];
  c = &g_clients[s->owner];
  if (!c->active || c->ptr_id == 0)
    return;
  sx = g_ptr_x - s->x;
  sy = g_ptr_y - s->y;
  wl_msg_init(&m, c->ptr_id, 0 /* wl_pointer.enter */);
  wl_msg_put_u32(&m, g_next_serial++);
  wl_msg_put_u32(&m, s->id);
  wl_msg_put_i32(&m, sx * 256);
  wl_msg_put_i32(&m, sy * 256);
  send_msg_to(s->owner, &m);
}

static void send_pointer_leave(int idx) {
  static struct wl_msg m;
  struct surface *s;
  struct client_conn *c;
  if (idx < 0)
    return;
  s = &g_surfaces[idx];
  c = &g_clients[s->owner];
  if (!c->active || c->ptr_id == 0)
    return;
  wl_msg_init(&m, c->ptr_id, 1 /* wl_pointer.leave */);
  wl_msg_put_u32(&m, g_next_serial++);
  wl_msg_put_u32(&m, s->id);
  send_msg_to(s->owner, &m);
}

static void pointer_update(bool moved, bool left_changed, bool left_down) {
  int hit;
  int old = g_ptr_surface;
  struct surface *s;

  hit = surface_at(g_ptr_x, g_ptr_y);
  if (hit != old) {
    if (old >= 0)
      send_pointer_leave(old);
    g_ptr_surface = hit;
    if (hit >= 0)
      send_pointer_enter(hit);
  }
  if (left_changed && left_down && hit >= 0) {
    focus_surface(hit);
    s = &g_surfaces[hit];
    fprintf(stderr, "wl: pointer click %s\n", surface_name(s));
    g_drag = hit;
    g_drag_off_x = g_ptr_x - s->x;
    g_drag_off_y = g_ptr_y - s->y;
    send_pointer_button(hit, 0x110 /* BTN_LEFT */, 1);
  }
  if (left_changed && !left_down) {
    if (g_drag >= 0) {
      struct surface *ds = &g_surfaces[g_drag];

      send_pointer_button(g_drag, 0x110, 0);
      fprintf(stderr, "wl: drag %s %d %d\n", surface_name(ds), ds->x, ds->y);
    }
    g_drag = -1;
  }
  if (moved && g_drag >= 0 && left_down) {
    struct surface *ds = &g_surfaces[g_drag];
    ds->x = g_ptr_x - g_drag_off_x;
    ds->y = g_ptr_y - g_drag_off_y;
    if (ds->x < 0)
      ds->x = 0;
    if (ds->y < 14)
      ds->y = 14;
  }
  if (moved && hit >= 0 && g_drag < 0) {
    struct surface *hs = &g_surfaces[hit];
    send_pointer_motion(hit, g_ptr_x - hs->x, g_ptr_y - hs->y);
  }
  compose();
}

static void send_key_to_focus(uint32_t key, uint32_t state) {
  static struct wl_msg m;
  struct surface *s;
  struct client_conn *c;
  if (g_focus < 0 || g_focus >= MAX_SURFACES)
    return;
  s = &g_surfaces[g_focus];
  if (s->id == 0 || !s->mapped || s->closed)
    return;
  if (s->owner < 0 || s->owner >= MAX_CLIENTS)
    return;
  c = &g_clients[s->owner];
  if (!c->active || c->kbd_id == 0)
    return;
  wl_msg_init(&m, c->kbd_id, WL_KEYBOARD_KEY);
  wl_msg_put_u32(&m, g_next_serial++);
  wl_msg_put_u32(&m, 0);
  wl_msg_put_u32(&m, key);
  wl_msg_put_u32(&m, state);
  send_msg_to(s->owner, &m);
}

static void send_close_focused(void) {
  static struct wl_msg m;
  struct surface *s;
  if (g_focus < 0 || g_focus >= MAX_SURFACES)
    return;
  s = &g_surfaces[g_focus];
  if (s->id == 0 || s->toplevel_id == 0)
    return;
  wl_msg_init(&m, s->toplevel_id, XDG_TOPLEVEL_CLOSE);
  send_msg_to(s->owner, &m);
  printf("wl: close %s\n", surface_name(s));
  fflush(stdout);
}

static void handle_stdin_byte(uint8_t ch) {
  if (ch == '\t') {
    cycle_focus();
    compose();
    return;
  }
  if (ch == 0x17) { /* Ctrl-W */
    send_close_focused();
    return;
  }
  /* Forward as press+release to focused client. */
  send_key_to_focus((uint32_t)ch, WL_KEYBOARD_KEY_STATE_PRESSED);
  send_key_to_focus((uint32_t)ch, WL_KEYBOARD_KEY_STATE_RELEASED);
}

struct pool {
  uint32_t id;
  int owner;
  char path[128];
};
static struct pool g_pools[8];

static struct pool *find_pool(uint32_t id) {
  size_t i;
  for (i = 0; i < 8; i++)
    if (g_pools[i].id == id)
      return &g_pools[i];
  return NULL;
}
static struct pool *alloc_pool(uint32_t id) {
  size_t i;
  struct pool *p = find_pool(id);
  if (p != NULL)
    return p;
  for (i = 0; i < 8; i++) {
    if (g_pools[i].id == 0) {
      memset(&g_pools[i], 0, sizeof(g_pools[i]));
      g_pools[i].id = id;
      g_pools[i].owner = g_cur_client;
      return &g_pools[i];
    }
  }
  return NULL;
}

static void destroy_surface(uint32_t id) {
  int idx = surface_index(id);
  if (idx < 0)
    return;
  if (g_drag == idx)
    g_drag = -1;
  if (g_ptr_surface == idx)
    g_ptr_surface = -1;
  memset(&g_surfaces[idx], 0, sizeof(g_surfaces[idx]));
  if (g_focus == idx) {
    g_focus = -1;
    ensure_focus();
  }
  compose();
}

static void handle_message(uint32_t obj, uint16_t op, const uint8_t *p,
                           uint32_t size) {
  static struct wl_msg m;
  struct surface *surf;
  struct pool *pool;
  size_t i;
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
    send_msg_cur(&m);
    wl_msg_init(&m, WL_DISPLAY_ID, WL_DISPLAY_DELETE_ID);
    wl_msg_put_u32(&m, cb);
    send_msg_cur(&m);
    return;
  }
  if (obj == 2 && op == WL_REGISTRY_BIND) {
    uint32_t name = wl_rd_u32(p);
    uint32_t slen = wl_rd_u32(p + 4);
    uint32_t padded = (slen + 3U) & ~3U;
    uint32_t new_id = wl_rd_u32(p + 4 + 4 + padded + 4);
    if (name == WL_NAME_SEAT) {
      wl_msg_init(&m, new_id, WL_SEAT_CAPABILITIES);
      wl_msg_put_u32(&m, WL_SEAT_CAP_KEYBOARD | WL_SEAT_CAP_POINTER);
      send_msg_cur(&m);
      wl_msg_init(&m, new_id, WL_SEAT_NAME);
      wl_msg_put_str(&m, "seat0");
      send_msg_cur(&m);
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
      send_msg_cur(&m);
      wl_msg_init(&m, new_id, WL_OUTPUT_MODE);
      wl_msg_put_u32(&m, WL_OUTPUT_MODE_CURRENT);
      wl_msg_put_i32(&m, (int32_t)g_w);
      wl_msg_put_i32(&m, (int32_t)g_h);
      wl_msg_put_i32(&m, 60000);
      send_msg_cur(&m);
      wl_msg_init(&m, new_id, WL_OUTPUT_DONE);
      send_msg_cur(&m);
    }
    return;
  }

  if (obj == 3 && op == WL_COMPOSITOR_CREATE_SURFACE) {
    alloc_surface(wl_rd_u32(p));
    return;
  }

  if (obj == 4 && op == WL_SHM_CREATE_POOL) {
    uint32_t new_id = wl_rd_u32(p);
    uint32_t slen = wl_rd_u32(p + 4);
    uint32_t n = slen;
    struct pool *np = alloc_pool(new_id);
    if (np != NULL) {
      if (n >= sizeof(np->path))
        n = sizeof(np->path) - 1;
      memcpy(np->path, p + 8, n);
      np->path[n] = '\0';
      while (n > 0 && np->path[n - 1] == '\0')
        np->path[--n] = '\0';
    }
    return;
  }

  pool = find_pool(obj);
  if (pool != NULL) {
    if (op == WL_SHM_POOL_CREATE_BUFFER) {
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
        strncpy(b->path, pool->path, sizeof(b->path) - 1);
        b->path[sizeof(b->path) - 1] = '\0';
      }
      return;
    }
    if (op == WL_SHM_POOL_DESTROY) {
      memset(pool, 0, sizeof(*pool));
      return;
    }
  }

  if (obj == 5 && op == WL_SEAT_GET_POINTER) {
    if (g_cur_client >= 0)
      g_clients[g_cur_client].ptr_id = wl_rd_u32(p);
    return;
  }
  if (obj == 5 && op == WL_SEAT_GET_KEYBOARD) {
    uint32_t kid = wl_rd_u32(p);
    if (g_cur_client >= 0)
      g_clients[g_cur_client].kbd_id = kid;
    wl_msg_init(&m, kid, WL_KEYBOARD_KEYMAP);
    wl_msg_put_u32(&m, WL_KEYBOARD_KEYMAP_FORMAT_NO_KEYMAP);
    wl_msg_put_i32(&m, 0);
    wl_msg_put_u32(&m, 0);
    send_msg_cur(&m);
    if (g_focus >= 0 && g_surfaces[g_focus].owner == g_cur_client) {
      wl_msg_init(&m, kid, WL_KEYBOARD_ENTER);
      wl_msg_put_u32(&m, g_next_serial++);
      wl_msg_put_u32(&m, g_surfaces[g_focus].id);
      wl_msg_put_u32(&m, 0);
      send_msg_cur(&m);
    }
    return;
  }

  if (obj == 6 && op == XDG_WM_BASE_GET_XDG_SURFACE) {
    uint32_t xdg_id = wl_rd_u32(p);
    uint32_t surf_id = wl_rd_u32(p + 4);
    surf = find_surface(surf_id);
    if (surf != NULL)
      surf->xdg_surface_id = xdg_id;
    return;
  }
  if (obj == 6 && op == XDG_WM_BASE_PONG)
    return;

  /* xdg_surface */
  for (i = 0; i < MAX_SURFACES; i++) {
    if (g_surfaces[i].xdg_surface_id == obj && obj != 0) {
      if (op == XDG_SURFACE_GET_TOPLEVEL) {
        g_surfaces[i].toplevel_id = wl_rd_u32(p);
        send_configure(&g_surfaces[i]);
        return;
      }
      if (op == XDG_SURFACE_ACK_CONFIGURE || op == XDG_SURFACE_DESTROY)
        return;
    }
  }

  /* toplevel */
  for (i = 0; i < MAX_SURFACES; i++) {
    if (g_surfaces[i].toplevel_id == obj && obj != 0) {
      if (op == XDG_TOPLEVEL_DESTROY) {
        destroy_surface(g_surfaces[i].id);
        return;
      }
      /* set_title, set_app_id, min/max/fullscreen etc: ignore */
      return;
    }
  }

  /* surface */
  surf = find_surface(obj);
  if (surf != NULL) {
    if (op == WL_SURFACE_ATTACH) {
      surf->buf_id = wl_rd_u32(p);
      return;
    }
    if (op == WL_SURFACE_COMMIT) {
      int idx;
      surf->mapped = (surf->buf_id != 0);
      idx = surface_index(obj);
      if (surf->mapped && surf->id == 110 && g_focus != idx) {
        if (g_focus < 0)
          ensure_focus();
        else
          focus_surface(idx);
      } else {
        ensure_focus();
      }
      compose();
      if (surf->buf_id != 0) {
        wl_msg_init(&m, surf->buf_id, WL_BUFFER_RELEASE);
        send_msg_to(surf->owner, &m);
      }
      return;
    }
    if (op == WL_SURFACE_DAMAGE || op == 9)
      return;
    if (op == WL_SURFACE_DESTROY) {
      destroy_surface(obj);
      return;
    }
  }

  /* pointer */
  if (g_cur_client >= 0 && g_clients[g_cur_client].active &&
      g_clients[g_cur_client].ptr_id == obj) {
    /* set_cursor or other pointer requests: ignore */
    return;
  }

  /* buffer */
  if (op == WL_BUFFER_DESTROY) {
    struct wl_buffer *b = find_buffer(obj);
    if (b != NULL)
      memset(b, 0, sizeof(*b));
    return;
  }
}

static void spawn_client(const char *path, char *const argv[]) {
  pid_t pid = fork();
  if (pid == 0) {
    int fd = open("/dev/null", O_RDONLY);
    if (fd >= 0) {
      dup2(fd, 0);
      if (fd != 0)
        close(fd);
    }
    execv(path, argv);
    _exit(127);
  }
}

int main(int argc, char **argv) {
  struct sockaddr_in addr;
  int one = 1;
  int mouse_fd;
  uint8_t buf[8192];
  (void)argc;
  (void)argv;

  if (gpu_init() < 0) {
    fprintf(stderr, "wl: gpu init failed\n");
    return 1;
  }
  fb_fill(0x00101820U);
  fb_text(8, 8, "atto wayland wm", 0x00e0e0e0U, 0x00101820U);
  gpu_flip();

  mouse_fd = open("/dev/input/mouse0", O_RDONLY);
  if (mouse_fd < 0)
    fprintf(stderr, "wl: no mouse device\n");

  g_sfd = socket(AF_INET, SOCK_DGRAM, 0);
  if (g_sfd < 0) {
    perror("socket");
    return 1;
  }
  setsockopt(g_sfd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
  memset(&addr, 0, sizeof(addr));
  addr.sin_family = AF_INET;
  addr.sin_port = htons(5000);
  addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  if (bind(g_sfd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
    perror("bind");
    return 1;
  }

  printf("wl: compositor ready\n");
  fflush(stdout);

  if (argc > 1 && strcmp(argv[1], "demo") == 0) {
    static char *vargv[] = {(char *)"/bin/wl_view", (char *)"/share/sample.ppm",
                            NULL};
    static char *targv[] = {(char *)"/bin/wl_term", NULL};
    spawn_client("/bin/wl_view", vargv);
    spawn_client("/bin/wl_term", targv);
  }

  for (;;) {
    struct pollfd pfds[2];
    int nfd = 2;

    pfds[0].fd = g_sfd;
    pfds[0].events = POLLIN;
    pfds[0].revents = 0;
    pfds[1].fd = 0;
    pfds[1].events = POLLIN;
    pfds[1].revents = 0;

    if (poll(pfds, (nfds_t)nfd, 50) < 0) {
      if (errno == EINTR)
        continue;
    }

    if ((pfds[1].revents & POLLIN) != 0) {
      uint8_t c;
      ssize_t rr = read(0, &c, 1);
      if (rr > 0)
        handle_stdin_byte(c);
    }

    if ((pfds[0].revents & POLLIN) != 0) {
      struct sockaddr_in from;
      socklen_t from_len = sizeof(from);
      ssize_t r = recvfrom(g_sfd, buf, sizeof(buf), 0, (struct sockaddr *)&from,
                           &from_len);
      if (r > 0) {
        int ci = find_client(&from);
        size_t off = 0;
        size_t have = (size_t)r;
        if (ci >= 0) {
          g_cur_client = ci;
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
    }

    /* poll mouse */
    if (mouse_fd >= 0) {
      struct mouse_event mev;
      ssize_t mr = read(mouse_fd, &mev, sizeof(mev));
      if (mr == (ssize_t)sizeof(mev)) {
        int32_t nx = g_ptr_x + (int32_t)mev.dx;
        int32_t ny = g_ptr_y - (int32_t)mev.dy; /* PS/2 Y up */
        bool left = mev.left;
        bool moved = (mev.dx != 0 || mev.dy != 0);
        bool left_changed = (left != g_ptr_left);
        if (nx < 0)
          nx = 0;
        if (ny < 0)
          ny = 0;
        if ((uint32_t)nx >= g_w)
          nx = (int32_t)g_w - 1;
        if ((uint32_t)ny >= g_h)
          ny = (int32_t)g_h - 1;
        g_ptr_x = nx;
        g_ptr_y = ny;
        g_ptr_left = left;
        if (moved || left_changed)
          pointer_update(moved, left_changed, left);
      }
    }
  }

  close(g_sfd);
  return 0;
}
