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
  i=0
  while [ "$i" -lt 45 ]; do
    if grep -q "atto# " "$log" 2>/dev/null; then
      break
    fi
    sleep 1
    i=$((i + 1))
  done
  printf 'echo uefi-ok\r'
  sleep 2
  printf 'exit\r'
  sleep 5
} | ATTO_QEMU_FIRMWARE=uefi \
  "$(dirname "$0")/run-qemu.sh" "$iso" 60 "$log" || true

for marker in \
  "atto: booted" \
  "atto# " \
  "uefi-ok" \
  "atto: halting"; do
  if ! grep -q "$marker" "$log"; then
    echo "uefi-boot-check: missing marker: $marker" >&2
    cat "$log" >&2
    exit 1
  fi
done

echo "uefi-boot-check: passed"
