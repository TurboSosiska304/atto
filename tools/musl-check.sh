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
  printf 'muslhello\r'
  sleep 2
  printf 'exit\r'
} | "$(dirname "$0")/run-qemu.sh" "$iso" 30 "$log" || true

for marker in \
  "musl hello ok" \
  "atto: halting"; do
  if ! grep -q "$marker" "$log"; then
    echo "musl-check: missing marker: $marker" >&2
    cat "$log" >&2
    exit 1
  fi
done

echo "musl-check: passed"
