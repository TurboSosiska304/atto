#!/bin/sh
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at http://mozilla.org/MPL/2.0/.

set -eu

if [ "$#" -ne 1 ]; then
  echo "usage: $0 <atto.iso>" >&2
  exit 2
fi

iso=$1
log=$(mktemp)
trap 'rm -f "$log"' EXIT HUP INT TERM

{
  sleep 2
  printf 'muxtest\r'
  sleep 8
} | "$(dirname "$0")/run-qemu.sh" "$iso" 30 "$log" || true

for marker in \
  "MUXTEST START" \
  "MUXTEST OK eventfd_create" \
  "MUXTEST OK eventfd_poll_empty" \
  "MUXTEST OK eventfd_write" \
  "MUXTEST OK eventfd_poll_ready" \
  "MUXTEST OK eventfd_read" \
  "MUXTEST OK eventfd_nonblock_eagain" \
  "MUXTEST OK timerfd_create" \
  "MUXTEST OK timerfd_settime" \
  "MUXTEST OK timerfd_poll_ready" \
  "MUXTEST OK timerfd_read" \
  "MUXTEST OK timerfd_nonblock_eagain" \
  "MUXTEST OK epoll_create1" \
  "MUXTEST OK epoll_ctl_add" \
  "MUXTEST OK epoll_wait_empty" \
  "MUXTEST OK epoll_wait_ready" \
  "MUXTEST OK epoll_ctl_mod" \
  "MUXTEST OK epoll_wait_mod_ready" \
  "MUXTEST OK epoll_ctl_del" \
  "MUXTEST OK epoll_reject_epollet" \
  "MUXTEST OK epoll_reject_oneshot" \
  "MUXTEST OK epoll_wait_timeout" \
  "MUXTEST OK pipe2" \
  "MUXTEST OK pipe_poll_writable" \
  "MUXTEST OK pipe_poll_readable" \
  "MUXTEST OK pipe_epoll_readable" \
  "MUXTEST OK socket_create" \
  "MUXTEST OK socket_bind" \
  "MUXTEST OK socket_listen" \
  "MUXTEST OK accept_nonblock_eagain" \
  "MUXTEST OK socket_shutdown" \
  "MUXTEST OK accept_poll_ready" \
  "MUXTEST OK shutdown_epoll_wakeup" \
  "MUXTEST OK select_timeout" \
  "MUXTEST PASS"; do
  if ! grep -q "$marker" "$log"; then
    echo "multiplex-check: missing marker: $marker" >&2
    cat "$log" >&2
    exit 1
  fi
done

if grep -q "MUXTEST FAIL" "$log"; then
  echo "multiplex-check: test reported failure" >&2
  cat "$log" >&2
  exit 1
fi

echo "multiplex-check: passed"
