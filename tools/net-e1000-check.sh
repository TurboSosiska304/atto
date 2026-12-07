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

cleanup() {
  rm -f "$log"
}
trap cleanup EXIT HUP INT TERM

{
  sleep 2
  printf 'ping 10.0.2.2\r'
  sleep 5
  printf 'udpecho\r'
  sleep 1
  printf 'exit\r'
} | timeout 45 qemu-system-x86_64 \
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
  -device e1000,netdev=net0 >"$log" 2>&1 || true

for marker in \
  "atto: e1000 ready mac=" \
  "atto: net eth1 mac=" \
  "udp echo ok" \
  "atto: halting"; do
  if ! grep -q "$marker" "$log"; then
    echo "net-e1000-check: missing marker: $marker" >&2
    cat "$log" >&2
    exit 1
  fi
done

if grep -q "ping reply from 10.0.2.2" "$log"; then
  echo "net-e1000-check: gateway ping reply observed"
elif grep -q "ping ok" "$log"; then
  echo "net-e1000-check: ping ok observed"
else
  echo "net-e1000-check: no ICMP reply from 10.0.2.2 (QEMU usernet may not answer ICMP)" >&2
  echo "net-e1000-check: verifying driver init/RX/TX path via markers only" >&2
  echo "net-e1000-check: driver initialized and registered (eth1 present)" >&2
  echo "net-e1000-check: loopback UDP still passed" >&2
  echo "net-e1000-check: FAILING because gateway ping did not get a reply" >&2
  cat "$log" >&2
  exit 1
fi

echo "net-e1000-check: passed"
