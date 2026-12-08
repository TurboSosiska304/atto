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
pcap=$(mktemp)
trap 'rm -f "$log" "$pcap"' EXIT HUP INT TERM

{
  sleep 4
  printf 'dhcp usb0\r'
  sleep 8
  printf 'ping 10.0.2.2\r'
  sleep 10
  printf 'nslookup example.com\r'
  sleep 8
  printf 'exit\r'
} | timeout 120 qemu-system-x86_64 \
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
  -object filter-dump,id=f1,netdev=usbnet0,file="$pcap" \
  -netdev user,id=usbnet0 \
  -device qemu-xhci,id=xhci \
  -device usb-net,netdev=usbnet0,bus=xhci.0 >"$log" 2>&1 || true

for marker in \
  "atto: usb cdc rndis" \
  "atto: usb net usb0 mac="; do
  if ! grep -q "$marker" "$log"; then
    echo "usb-net-check: missing marker: $marker" >&2
    if grep -q "atto: usb" "$log"; then
      echo "usb-net-check: usb markers seen:" >&2
      grep "atto: usb" "$log" >&2 || true
    fi
    cat "$log" >&2
    exit 1
  fi
done

if ! grep -q "dhcp: ip=" "$log"; then
  echo "usb-net-check: missing DHCP success marker" >&2
  cat "$log" >&2
  exit 1
fi

if ! grep -q "atto: netcfg usb0 ip=" "$log"; then
  echo "usb-net-check: missing usb0 netcfg marker" >&2
  cat "$log" >&2
  exit 1
fi

if grep -q "ping reply from 10.0.2.2" "$log"; then
  echo "usb-net-check: gateway ICMP reply received"
elif grep -q "ping timeout" "$log"; then
  echo "usb-net-check: DHCP ok but ping timeout over usb0" >&2
  cat "$log" >&2
  exit 1
elif grep -q "ping: send failed" "$log"; then
  echo "usb-net-check: ping send failed over usb0" >&2
  cat "$log" >&2
  exit 1
else
  echo "usb-net-check: missing deterministic ping evidence" >&2
  cat "$log" >&2
  exit 1
fi

if grep -q "dns: " "$log"; then
  echo "usb-net-check: DNS reply observed"
else
  echo "usb-net-check: DNS reply not observed (non-fatal)"
fi

if [ ! -s "$pcap" ]; then
  echo "usb-net-check: missing TX evidence (no pcap captured)" >&2
  cat "$log" >&2
  exit 1
fi

echo "usb-net-check: passed"
