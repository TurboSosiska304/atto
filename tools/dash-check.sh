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
work=$(mktemp -d "${TMPDIR:-/tmp}/atto-dash-check.XXXXXX")
log="$work/serial.log"
fifo="$work/stdin"
qemu_pid=""

cleanup() {
  if [ -n "$qemu_pid" ]; then
    kill "$qemu_pid" 2>/dev/null || true
    wait "$qemu_pid" 2>/dev/null || true
  fi
  rm -rf "$work"
}
trap cleanup EXIT HUP INT TERM

prompt_count() {
  grep -o 'atto# ' "$log" 2>/dev/null | wc -l | tr -d ' '
}

wait_for_prompts() {
  want="$1"
  limit="$2"
  waited=0
  while [ "$waited" -lt "$limit" ]; do
    if [ "$(prompt_count)" -ge "$want" ]; then
      return 0
    fi
    if [ -n "$qemu_pid" ] && ! kill -0 "$qemu_pid" 2>/dev/null; then
      return 1
    fi
    sleep 1
    waited=$((waited + 1))
  done
  return 1
}

wait_for_log() {
  marker="$1"
  limit="$2"
  waited=0
  while [ "$waited" -lt "$limit" ]; do
    if grep -q "$marker" "$log" 2>/dev/null; then
      return 0
    fi
    if [ -n "$qemu_pid" ] && ! kill -0 "$qemu_pid" 2>/dev/null; then
      return 1
    fi
    sleep 1
    waited=$((waited + 1))
  done
  return 1
}

send_chars() {
  rest="$1"
  while [ -n "$rest" ]; do
    ch=${rest%"${rest#?}"}
    printf '%s' "$ch" >&3
    sleep 0.01
    rest=${rest#?}
  done
}

mkfifo "$fifo"
: > "$log"
"$(dirname "$0")/run-qemu.sh" "$iso" 240 "$log" <"$fifo" >/dev/null 2>&1 &
qemu_pid=$!
exec 3<>"$fifo"

if ! wait_for_prompts 1 60; then
  echo "dash-check: guest shell did not become ready" >&2
  tail -n 160 "$log" >&2 || true
  exit 1
fi
cr=$(printf '\r')
send_chars "dash /bin/dashtest.sh$cr"
if ! wait_for_prompts 2 60; then
  echo "dash-check: dashtest did not return to prompt" >&2
  tail -n 160 "$log" >&2 || true
  exit 1
fi
send_chars "/bin/dash /bin/dashmmaptest.sh$cr"
if ! wait_for_prompts 3 180; then
  echo "dash-check: dashmmaptest did not return to prompt" >&2
  tail -n 160 "$log" >&2 || true
  exit 1
fi
send_chars "exit$cr"
wait_for_log "atto: halting" 15 || true
exec 3>&-
kill "$qemu_pid" 2>/dev/null || true
wait "$qemu_pid" 2>/dev/null || true
qemu_pid=""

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
