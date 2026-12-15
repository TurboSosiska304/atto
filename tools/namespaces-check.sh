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
  printf 'nstest\r'
  sleep 8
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
  -no-reboot >"$log" 2>&1 || true

for marker in \
  "nstest: start" \
  "nstest: proc ns fields ok" \
  "nstest: uts/ipc ok" \
  "nstest: mntns ok" \
  "nstest: pidns ok" \
  "nstest: cgroup pids ok" \
  "nstest: cgroup mem ok" \
  "nstest: cgroup cpu ok" \
  "nstest: all ok"; do
  if ! grep -q "$marker" "$log"; then
    echo "namespaces-check: missing marker: $marker" >&2
    tail -n 160 "$log" >&2 || true
    exit 1
  fi
done

if grep -q "PANIC:" "$log"; then
  echo "namespaces-check: panic during test" >&2
  exit 1
fi

echo "namespaces-check: passed"
