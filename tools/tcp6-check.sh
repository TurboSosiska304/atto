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
log_virtio=$(mktemp)
log_e1000=$(mktemp)
trap 'rm -f "$log_virtio" "$log_e1000"' EXIT HUP INT TERM

run_case() {
  dev="$1"
  log="$2"
  marker="$3"
  shift 3

  {
    sleep 3
    printf 'tcpecho6\r'
    sleep 5
    printf 'exit\r'
  } | timeout 90 qemu-system-x86_64 \
    -M q35 \
    -accel tcg \
    -cpu max \
    -m 2G \
    -cdrom "$iso" \
    -boot d \
    -serial stdio \
    -monitor none \
    -display none \
    -no-reboot \
    "$@" >"$log" 2>&1 || true

  for needle in \
    "$marker" \
    "tcp6 echo ok" \
    "atto: halting"; do
    if ! grep -q "$needle" "$log"; then
      echo "tcp6-check: missing marker for $dev: $needle" >&2
      cat "$log" >&2
      exit 1
    fi
  done
}

run_case virtio "$log_virtio" "atto: virtio-net ready mac=" \
  -netdev user,id=net0,ipv6=on \
  -device virtio-net-pci,netdev=net0

run_case e1000 "$log_e1000" "atto: e1000 ready mac=" \
  -netdev user,id=net0,ipv6=on \
  -device e1000,netdev=net0

echo "tcp6-check: passed"
