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
  printf 'dash /bin/dashtest.sh\r'
  sleep 4
  printf '/bin/dash /bin/dashmmaptest.sh\r'
  sleep 45
  printf 'exit\r'
} | "$(dirname "$0")/run-qemu.sh" "$iso" 120 "$log" || true

for marker in \
  "dash ok" \
  "hello world" \
  "pipe hi" \
  "redir redir" \
  "n1" \
  "n2" \
  "n3" \
  "ifok" \
  "caseok" \
  "dash script done" \
  "dash-mmap last=hello world number 29" \
  "dash-mmap ok" \
  "atto: halting"; do
  if ! grep -q "$marker" "$log"; then
    echo "dash-check: missing marker: $marker" >&2
    cat "$log" >&2
    exit 1
  fi
done

echo "dash-check: passed"
