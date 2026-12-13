/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

/* Host tests for the Wayland-shaped wire helpers. */

#include "wayland/wl_proto.h"

#include <assert.h>
#include <stdint.h>
#include <string.h>

void test_wl_msg_header(void) {
  struct wl_msg msg;

  wl_msg_init(&msg, 7, WL_SURFACE_COMMIT);
  assert(msg.len == 8);
  assert(wl_rd_u32(msg.buf + 0) == 7);
  assert(wl_rd_u32(msg.buf + 4) == WL_SURFACE_COMMIT);
  wl_msg_finish(&msg);
  assert(wl_rd_u32(msg.buf + 4) == ((8U << 16) | WL_SURFACE_COMMIT));
}

void test_wl_msg_u32(void) {
  struct wl_msg msg;

  wl_msg_init(&msg, 2, 3);
  wl_msg_put_u32(&msg, 0x11223344U);
  wl_msg_put_i32(&msg, -1);
  assert(msg.len == 16);
  assert(wl_rd_u32(msg.buf + 8) == 0x11223344U);
  assert(wl_rd_i32(msg.buf + 12) == -1);
}

void test_wl_msg_string_padding(void) {
  struct wl_msg msg;

  wl_msg_init(&msg, 1, 0);
  wl_msg_put_str(&msg, "abc");
  /* length word + 4 bytes including NUL, already 4-aligned */
  assert(msg.len == 16);
  assert(wl_rd_u32(msg.buf + 8) == 4);
  assert(memcmp(msg.buf + 12, "abc\0", 4) == 0);

  wl_msg_init(&msg, 1, 0);
  wl_msg_put_str(&msg, "ab");
  /* 3 bytes round up to 4 */
  assert(msg.len == 16);
  assert(wl_rd_u32(msg.buf + 8) == 3);
  assert(memcmp(msg.buf + 12, "ab\0", 3) == 0);
  assert(msg.buf[15] == 0);
}

void test_wl_msg_finish_size(void) {
  struct wl_msg msg;
  uint32_t header;

  wl_msg_init(&msg, 9, 4);
  wl_msg_put_u32(&msg, 1);
  wl_msg_put_u32(&msg, 2);
  wl_msg_finish(&msg);
  header = wl_rd_u32(msg.buf + 4);
  assert((header >> 16) == msg.len);
  assert((header & 0xffffU) == 4);
}

void test_wl_msg_bounds(void) {
  struct wl_msg msg;

  wl_msg_init(&msg, 1, 0);
  while (msg.len + 64 <= WL_MAX_MSG)
    wl_msg_put_str(&msg, "0123456789abcdef0123456789abcdef");
  assert(msg.len <= WL_MAX_MSG);
  /* A write that does not fit must be ignored, not overflow. */
  wl_msg_put_str(&msg, "0123456789abcdef0123456789abcdef");
  assert(msg.len <= WL_MAX_MSG);
}

void test_wl_read_helpers(void) {
  const uint8_t bytes[4] = {0x78, 0x56, 0x34, 0x12};

  assert(wl_rd_u32(bytes) == 0x12345678U);
  assert(wl_rd_i32(bytes) == 0x12345678);
}
