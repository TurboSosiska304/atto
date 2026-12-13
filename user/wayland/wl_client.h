/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#pragma once

#include "wl_proto.h"

#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

static inline int wl_connect(uint16_t port) {
  int fd = socket(AF_INET, SOCK_DGRAM, 0);
  struct sockaddr_in addr;
  if (fd < 0)
    return -1;
  memset(&addr, 0, sizeof(addr));
  addr.sin_family = AF_INET;
  addr.sin_port = htons(port);
  addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  if (connect(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
    close(fd);
    return -1;
  }
  return fd;
}

static inline int wl_send_all(int fd, const void *buf, size_t len) {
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

static uint8_t wl_outbuf[16384];
static size_t wl_outlen;

static inline int wl_send(struct wl_msg *m, int fd) {
  (void)fd;
  wl_msg_finish(m);
  if (wl_outlen + m->len > sizeof(wl_outbuf))
    return -1;
  memcpy(wl_outbuf + wl_outlen, m->buf, m->len);
  wl_outlen += m->len;
  return 0;
}

static inline int wl_flush(int fd) {
  int r = 0;
  if (wl_outlen > 0)
    r = wl_send_all(fd, wl_outbuf, wl_outlen);
  wl_outlen = 0;
  return r;
}
