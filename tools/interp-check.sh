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

# CI runners can take longer than a couple of seconds to reach the shell.
# Feed the command a few times so a slow boot does not lose it; extra runs
# only repeat the same check.
{
  sleep 4
  printf 'interpmain\r'
  sleep 4
  printf 'interpmain\r'
  sleep 4
  printf 'interpmain\r'
  sleep 4
  printf 'exit\r'
} | "$(dirname "$0")/run-qemu.sh" "$iso" 45 "$log" || true

for marker in \
  "interp: AT_BASE ok AT_ENTRY ok AT_PHDR ok" \
  "atto: halting"; do
  if ! grep -q "$marker" "$log"; then
    echo "interp-check: missing marker: $marker" >&2
    cat "$log" >&2
    exit 1
  fi
done

if grep -q "INTERPMAIN: BAD" "$log"; then
  echo "interp-check: main executable ran instead of interpreter" >&2
  cat "$log" >&2
  exit 1
fi

echo "interp-check: passed"
