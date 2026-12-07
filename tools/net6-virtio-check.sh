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
  sleep 3
  printf 'ping6 fec0::2\r'
  sleep 6
  printf 'udpecho6\r'
  sleep 2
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
  -netdev user,id=net0,ipv6=on \
  -device virtio-net-pci,netdev=net0 >"$log" 2>&1 || true

for marker in \
  "atto: virtio-net ready mac=" \
  "atto: net eth0 ipv6-global=fec0::15" \
  "ping6 ok" \
  "udp6 echo ok" \
  "atto: halting"; do
  if ! grep -q "$marker" "$log"; then
    echo "net6-virtio-check: missing marker: $marker" >&2
    cat "$log" >&2
    exit 1
  fi
done

echo "net6-virtio-check: passed"
