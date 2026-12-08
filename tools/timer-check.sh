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
  printf 'timertest\r'
  sleep 8
  printf 'exit\r'
} | "$(dirname "$0")/run-qemu.sh" "$iso" 45 "$log" || true

for marker in \
  "timertest: elapsed_ms=" \
  "timertest: ok" \
  "atto: halting"; do
  if ! grep -q "$marker" "$log"; then
    echo "timer-check: missing marker: $marker" >&2
    cat "$log" >&2
    exit 1
  fi
done

elapsed=$(sed -n 's/.*timertest: elapsed_ms=\([0-9][0-9]*\).*/\1/p' "$log" | tail -n 1)
if [ -z "$elapsed" ]; then
  echo "timer-check: could not parse elapsed_ms" >&2
  cat "$log" >&2
  exit 1
fi

if [ "$elapsed" -lt 1800 ] || [ "$elapsed" -gt 2200 ]; then
  echo "timer-check: elapsed ${elapsed}ms outside 1800..2200ms" >&2
  cat "$log" >&2
  exit 1
fi

echo "timer-check: passed elapsed_ms=${elapsed}"
