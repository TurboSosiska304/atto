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
  printf 'pwd\r'
  sleep 1
  printf 'mkdir /tmp\r'
  sleep 1
  printf 'cd /tmp\r'
  sleep 1
  printf 'pwd\r'
  sleep 1
  printf 'stat /tmp\r'
  sleep 1
  printf 'cd /\r'
  sleep 1
  printf 'rm /tmp\r'
  sleep 1
  printf 'hello one two\r'
  sleep 1
  printf 'pipetest\r'
  sleep 1
  printf 'duptest\r'
  sleep 1
  printf 'sigtest\r'
  sleep 1
  printf 'cowtest\r'
  sleep 1
  printf 'id\r'
  sleep 1
  printf 'cat /secret.txt\r'
  sleep 1
  printf 'drop\r'
  sleep 1
  printf 'id\r'
  sleep 1
  printf 'cat /secret.txt\r'
  sleep 1
  printf 'exit\r'
} | "$(dirname "$0")/run-qemu.sh" "$iso" 60 "$log" || true

for marker in \
  "atto# " \
  "built-ins: bg, cat, cd, drop, echo, exit, fg, help, id, jobs, kill, ls, mkdir, pwd, rm, stat, sync" \
  "/tmp" \
  "type=dir mode=755 uid=0 gid=0 size=0" \
  "hello args: one" \
  "hello from /bin/hello" \
  "pipe works" \
  "hello from initramfs" \
  "dup works" \
  "dup2 works" \
  "sigtest ok" \
  "cow child ok" \
  "cow parent ok" \
  "uid=0" \
  "root secret" \
  "uid=1000" \
  "sh: cannot open /secret.txt" \
  "atto: halting"; do
  if ! grep -q "$marker" "$log"; then
    echo "shell-check: missing marker: $marker" >&2
    cat "$log" >&2
    exit 1
  fi
done

echo "shell-check: passed"
