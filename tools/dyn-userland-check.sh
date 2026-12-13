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
log1=$(mktemp)
log2=$(mktemp)
trap 'rm -f "$log1" "$log2"' EXIT HUP INT TERM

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
  printf 'relrotest\r'
  sleep 2
  printf 'dash-dyn\n'
  sleep 3
  printf 'echo dash_noarg_ok\n'
  sleep 2
  printf 'exit\n'
  sleep 2
  printf 'exit\r'
} | "$(dirname "$0")/run-qemu.sh" "$iso" 60 "$log1" || true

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
  "bindnow: eager" \
  "relro: protected" \
  "relro: write faulted" \
  "dash_noarg_ok" \
  "atto: halting"; do
  if ! grep -q "$marker" "$log1"; then
    echo "dyn-userland-check: missing marker: $marker" >&2
    cat "$log1" >&2
    exit 1
  fi
done

if grep -aq "PANIC:" "$log1"; then
  echo "dyn-userland-check: panic" >&2
  cat "$log1" >&2
  exit 1
fi

aslr1=$(grep -aE "aslr: (disabled|exe=0x[0-9a-f]+ lib=0x[0-9a-f]+ stack=0x[0-9a-f]+)" "$log1" | head -1 | tr -d '\r' || true)
if [ -z "$aslr1" ]; then
  echo "dyn-userland-check: missing or malformed aslr marker" >&2
  cat "$log1" >&2
  exit 1
fi

{
  sleep 2
  printf 'muslhello-dyn\r'
  sleep 3
  printf 'exit\r'
} | "$(dirname "$0")/run-qemu.sh" "$iso" 45 "$log2" || true

aslr2=$(grep -aE "aslr: (disabled|exe=0x[0-9a-f]+ lib=0x[0-9a-f]+ stack=0x[0-9a-f]+)" "$log2" | head -1 | tr -d '\r' || true)
if [ -z "$aslr2" ]; then
  echo "dyn-userland-check: missing or malformed aslr marker on second boot" >&2
  cat "$log2" >&2
  exit 1
fi

if [ "$aslr1" = "aslr: disabled" ]; then
  if [ "$aslr2" != "aslr: disabled" ]; then
    echo "dyn-userland-check: aslr disabled mismatch across boots" >&2
    exit 1
  fi
  echo "dyn-userland-check: passed (aslr disabled)"
  exit 0
fi

if [ "$aslr1" = "$aslr2" ]; then
  echo "dyn-userland-check: aslr bases identical across boots: $aslr1" >&2
  cat "$log1" >&2
  cat "$log2" >&2
  exit 1
fi

exe1=$(printf '%s\n' "$aslr1" | sed -n 's/.*exe=\(0x[0-9a-f]*\).*/\1/p')
exe2=$(printf '%s\n' "$aslr2" | sed -n 's/.*exe=\(0x[0-9a-f]*\).*/\1/p')
lib1=$(printf '%s\n' "$aslr1" | sed -n 's/.*lib=\(0x[0-9a-f]*\).*/\1/p')
lib2=$(printf '%s\n' "$aslr2" | sed -n 's/.*lib=\(0x[0-9a-f]*\).*/\1/p')
stk1=$(printf '%s\n' "$aslr1" | sed -n 's/.*stack=\(0x[0-9a-f]*\).*/\1/p')
stk2=$(printf '%s\n' "$aslr2" | sed -n 's/.*stack=\(0x[0-9a-f]*\).*/\1/p')

if [ -z "$exe1" ] || [ -z "$exe2" ] || [ -z "$lib1" ] || [ -z "$lib2" ] || [ -z "$stk1" ] || [ -z "$stk2" ]; then
  echo "dyn-userland-check: failed to parse aslr fields" >&2
  exit 1
fi

if [ "$exe1" = "$exe2" ] || [ "$lib1" = "$lib2" ] || [ "$stk1" = "$stk2" ]; then
  echo "dyn-userland-check: some aslr bases did not change: $aslr1 / $aslr2" >&2
  exit 1
fi

echo "dyn-userland-check: passed ($aslr1 | $aslr2)"
