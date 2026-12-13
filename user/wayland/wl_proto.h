/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#pragma once

#include <stddef.h>
#include <stdint.h>

#define WL_DISPLAY_ID 1

/* Global names */
#define WL_NAME_COMPOSITOR 1
#define WL_NAME_SHM 2
#define WL_NAME_SEAT 3
#define WL_NAME_OUTPUT 4
#define WL_NAME_XDG_WM_BASE 5

/* wl_display */
#define WL_DISPLAY_ERROR 0
#define WL_DISPLAY_DELETE_ID 1
#define WL_DISPLAY_GET_REGISTRY 1
#define WL_DISPLAY_SYNC 0

/* wl_registry */
#define WL_REGISTRY_GLOBAL 0
#define WL_REGISTRY_GLOBAL_REMOVE 1
#define WL_REGISTRY_BIND 0

/* wl_callback */
#define WL_CALLBACK_DONE 0

/* wl_compositor */
#define WL_COMPOSITOR_CREATE_SURFACE 0
/* wl_surface */
#define WL_SURFACE_DESTROY 0
#define WL_SURFACE_ATTACH 1
#define WL_SURFACE_DAMAGE 2
#define WL_SURFACE_COMMIT 6

/* wl_shm */
#define WL_SHM_FORMAT_ARGB8888 0
#define WL_SHM_FORMAT_XRGB8888 1
#define WL_SHM_CREATE_POOL 0
#define WL_SHM_POOL_CREATE_BUFFER 0
#define WL_SHM_POOL_DESTROY 1
/* wl_buffer */
#define WL_BUFFER_DESTROY 0
#define WL_BUFFER_RELEASE 0

/* wl_seat */
#define WL_SEAT_CAP_POINTER 1
#define WL_SEAT_CAP_KEYBOARD 2
#define WL_SEAT_CAPABILITIES 0
#define WL_SEAT_NAME 1
#define WL_SEAT_GET_POINTER 0
#define WL_SEAT_GET_KEYBOARD 1

/* wl_keyboard */
#define WL_KEYBOARD_KEYMAP_FORMAT_NO_KEYMAP 0
#define WL_KEYBOARD_KEYMAP 0
#define WL_KEYBOARD_ENTER 1
#define WL_KEYBOARD_LEAVE 2
#define WL_KEYBOARD_KEY 3
#define WL_KEYBOARD_MODIFIERS 4
#define WL_KEYBOARD_KEY_STATE_RELEASED 0
#define WL_KEYBOARD_KEY_STATE_PRESSED 1

/* wl_output */
#define WL_OUTPUT_GEOMETRY 0
#define WL_OUTPUT_MODE 1
#define WL_OUTPUT_DONE 2
#define WL_OUTPUT_MODE_CURRENT 1

/* xdg_wm_base */
#define XDG_WM_BASE_GET_XDG_SURFACE 2
#define XDG_WM_BASE_PONG 3
#define XDG_WM_BASE_PING 0
/* xdg_surface */
#define XDG_SURFACE_DESTROY 0
#define XDG_SURFACE_GET_TOPLEVEL 1
#define XDG_SURFACE_ACK_CONFIGURE 4
#define XDG_SURFACE_CONFIGURE 0
/* xdg_toplevel */
#define XDG_TOPLEVEL_DESTROY 0
#define XDG_TOPLEVEL_SET_TITLE 2
#define XDG_TOPLEVEL_CONFIGURE 0
#define XDG_TOPLEVEL_CLOSE 1

#define WL_MAX_MSG 4096

struct wl_msg {
  uint8_t buf[WL_MAX_MSG];
  size_t len;
};

static inline void wl_msg_init(struct wl_msg *m, uint32_t obj, uint16_t op) {
  m->len = 8;
  ((uint32_t *)m->buf)[0] = obj;
  ((uint32_t *)m->buf)[1] = 0; /* filled on send */
  ((uint16_t *)m->buf)[2] = op;
}

static inline void wl_msg_put_u32(struct wl_msg *m, uint32_t v) {
  if (m->len + 4 > WL_MAX_MSG)
    return;
  *(uint32_t *)(m->buf + m->len) = v;
  m->len += 4;
}

static inline void wl_msg_put_i32(struct wl_msg *m, int32_t v) {
  wl_msg_put_u32(m, (uint32_t)v);
}

static inline void wl_msg_put_str(struct wl_msg *m, const char *s) {
  uint32_t n = 0;
  uint32_t padded;

  while (s[n] != '\0')
    n++;
  n++; /* include NUL */
  padded = (n + 3U) & ~3U;
  if (m->len + 4 + padded > WL_MAX_MSG)
    return;
  wl_msg_put_u32(m, n);
  for (uint32_t i = 0; i < n; i++)
    m->buf[m->len + i] = (uint8_t)s[i];
  for (uint32_t i = n; i < padded; i++)
    m->buf[m->len + i] = 0;
  m->len += padded;
}

static inline void wl_msg_finish(struct wl_msg *m) {
  ((uint32_t *)m->buf)[1] =
      ((uint32_t)m->len << 16) | (((uint32_t *)m->buf)[1] & 0xffffU);
}

static inline uint32_t wl_rd_u32(const uint8_t *p) {
  return *(const uint32_t *)p;
}

static inline int32_t wl_rd_i32(const uint8_t *p) {
  return *(const int32_t *)p;
}
