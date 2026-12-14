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

build_dir=$(dirname "$iso")
compile_db="$build_dir/compile_commands.json"
if [ -f "$compile_db" ]; then
  if ! grep -q -- "-fstack-protector-strong" "$compile_db"; then
    echo "security-check: stack protector flag not found in compile_commands.json" >&2
    exit 1
  fi
  echo "security-check: stack-protector flag ok"
else
  echo "security-check: compile_commands.json not found (skipping flag check)" >&2
fi

{
  sleep 2
  printf 'securitytest\r'
  sleep 8
  printf 'exit\r'
} | "$(dirname "$0")/run-qemu.sh" "$iso" 45 "$log" || true

for marker in \
  "atto: kstack guard ok" \
  "atto: wx self-check ok" \
  "security: start" \
  "security: root caps ok" \
  "security: rlimit lower ok" \
  "security: nofile ok" \
  "security: drop ok" \
  "security: setuid denied ok" \
  "security: rlimit raise denied ok" \
  "security: ok"; do
  if ! grep -q "$marker" "$log"; then
    echo "security-check: missing marker: $marker" >&2
    cat "$log" >&2
    exit 1
  fi
done

echo "security-check: passed"
