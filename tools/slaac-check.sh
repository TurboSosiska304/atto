#!/bin/sh
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at http://mozilla.org/MPL/2.0/.

set -eu

# QEMU usernet (slirp) does not send IPv6 Router Advertisements, so this check
# uses a deterministic in-kernel RA injection test hook (SYS_atto_net_inject_ra)
# exercised by the ra6test user program. This proves RA parsing, SLAAC address
# formation (prefix + EUI-64 IID), and default-router installation logic.

if [ "$#" -ne 1 ]; then
  echo "usage: $0 <atto.iso>" >&2
  exit 2
fi

iso=$1
log=$(mktemp)
trap 'rm -f "$log"' EXIT HUP INT TERM

{
  sleep 3
  printf 'ra6test\r'
  sleep 3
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
  "atto: net eth0 slaac ipv6=2001:db8:" \
  "ra6 slaac ok" \
  "atto: halting"; do
  if ! grep -q "$marker" "$log"; then
    echo "slaac-check: missing marker: $marker" >&2
    cat "$log" >&2
    exit 1
  fi
done

echo "slaac-check: passed"
