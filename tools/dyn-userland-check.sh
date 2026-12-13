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
  printf 'dyntest\r'
  sleep 2
  printf 'muslhello-dyn\r'
  sleep 3
  printf 'echo-dyn dyn echo ok\r'
  sleep 2
  printf 'dash-dyn -c true\r'
  sleep 2
  printf 'dltest\r'
  sleep 2
  printf 'dash-dyn\n'
  sleep 3
  printf 'echo dash_noarg_ok\n'
  sleep 2
  printf 'exit\n'
  sleep 2
  printf 'exit\r'
} | "$(dirname "$0")/run-qemu.sh" "$iso" 60 "$log" || true

for marker in \
  "ld-atto: loading" \
  "ld-atto: needed libdyn.so" \
  "ld-atto: jump" \
  "dyn: hello ok" \
  "musl hello ok" \
  "dyn echo ok" \
  "dlopen: ok" \
  "dlsym: ok" \
  "dlcall: ok" \
  "dlbad: rejected" \
  "dlclose: ok" \
  "dash_noarg_ok" \
  "atto: halting"; do
  if ! grep -q "$marker" "$log"; then
    echo "dyn-userland-check: missing marker: $marker" >&2
    cat "$log" >&2
    exit 1
  fi
done

if grep -q "PANIC:" "$log"; then
  echo "dyn-userland-check: panic" >&2
  cat "$log" >&2
  exit 1
fi

echo "dyn-userland-check: passed"
