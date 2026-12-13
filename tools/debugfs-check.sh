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
  printf 'debugfstest\r'
  sleep 4
  printf 'exit\r'
} | timeout 30 qemu-system-x86_64 \
  -M q35 \
  -accel tcg \
  -cpu max \
  -m 2G \
  -cdrom "$iso" \
  -boot d \
  -serial stdio \
  -monitor none \
  -display none \
  -no-reboot >"$log" 2>&1 || true

for marker in \
  "atto: debugfs mounted at /sys/kernel/debug" \
  "debugfs memory free ok" \
  "debugfs memory total ok" \
  "debugfs scheduler tasks ok" \
  "debugfs block devices ok" \
  "debugfs network devices ok" \
  "debugfs modules list ok" \
  "debugfs page-cache stats ok" \
  "debugfstest: all ok" \
  "atto: halting"; do
  if ! grep -q "$marker" "$log"; then
    echo "debugfs-check: missing marker: $marker" >&2
    tail -n 120 "$log" >&2 || true
    exit 1
  fi
done

if grep -q "PANIC:" "$log"; then
  echo "debugfs-check: panic during boot" >&2
  exit 1
fi

echo "debugfs-check: passed"
