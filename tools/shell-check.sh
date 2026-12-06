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
  printf 'help\r'
  sleep 1
  printf 'echo shell works\r'
  sleep 1
  printf 'exit\r'
} | "$(dirname "$0")/run-qemu.sh" "$iso" 20 "$log" || true

for marker in "atto# " "built-ins: echo, help, exit" "shell works" "atto: halting"; do
  if ! grep -q "$marker" "$log"; then
    echo "shell-check: missing marker: $marker" >&2
    cat "$log" >&2
    exit 1
  fi
done

echo "shell-check: passed"
