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
  printf 'dhcp\r'
  sleep 4
  printf 'ping 10.0.2.2\r'
  sleep 8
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
  -netdev user,id=net0 \
  -device virtio-net-pci,netdev=net0 >"$log" 2>&1 || true

for marker in \
  "dhcp: ip=10.0.2.15" \
  "ping reply from 10.0.2.2"; do
  if ! grep -q "$marker" "$log"; then
    echo "dhcp-check: missing marker: $marker" >&2
    cat "$log" >&2
    exit 1
  fi
done

echo "dhcp-check: passed"
